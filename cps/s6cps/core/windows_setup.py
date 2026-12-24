# SPDX-License-Identifier: LicenseRef-BSD-3-Clause-NoCommercial
# Copyright (C) 2026 Sentinel6 Systems
"""Set Up This Computer (Windows): give a radio in Firmware Update mode the
driver WinUSB, so that libusb can use it.

In normal mode the radio is a COM port and Windows has the driver for it. In
Firmware Update mode (USB ID 0483:df11) Windows selects no driver, or the one
of the TYT software, and libusb can use neither.

WinUSB is a part of Windows (winusb.inf). Nothing is downloaded or copied and
no certificate is added: Windows is told to use its own driver for this
device, as Device Manager does with "Let me pick from a list". Windows keeps
that for the device with this serial number, in each USB socket.

The change needs the administrator. This program starts itself a second time
with COMMAND, and Windows asks for the permission. That second run does the
work and gives the result as its exit code.
"""

import ctypes
import sys
from ctypes import POINTER, Structure, byref, c_int32, c_uint16, c_uint32, c_uint64, c_ubyte, c_void_p, c_wchar_p, sizeof

HARDWARE_ID = r"USB\VID_0483&PID_DF11"
DRIVER_ID = r"USB\MS_COMP_WINUSB"                   # the general entry of winusb.inf
SERVICE = "winusb"
USB_DEVICE_CLASS = "{88bae032-5a81-49f0-bc3d-a4ff138216d6}"
INTERFACE_GUID = "{5b1f1ad5-7c0f-4f3c-9a53-2c6d0e5f6a36}"     # libusb opens the device by its interface GUID
INTERFACE_VALUE = "DeviceInterfaceGUIDs"
COMMAND = "windows-driver-setup"                    # internal: the second run, as the administrator

OK, NO_RADIO, NO_DRIVER, RESTART = 0, 10, 11, 3010
ERROR_CANCELLED = 1223

CANCELED = "The setup was canceled. The computer was not changed."
DONE = "The computer is set up for the radio."
DONE_RESTART = "The setup is complete after Windows starts again."


class SetupError(Exception):
    pass


class CallError(Exception):
    def __init__(self, code):
        super().__init__("Windows error 0x%08X" % (code & 0xFFFFFFFF))
        self.code = code & 0xFFFFFFFF


# -- the structures of setupapi.h, 64-bit. c_uint16 and not c_wchar: the same size on each system -----

class Guid(Structure):
    _fields_ = [("a", c_uint32), ("b", c_uint16), ("c", c_uint16), ("d", c_ubyte * 8)]


class DevInfo(Structure):                           # SP_DEVINFO_DATA
    _fields_ = [("cbSize", c_uint32), ("ClassGuid", Guid), ("DevInst", c_uint32), ("Reserved", c_uint64)]


class InstallParams(Structure):                     # SP_DEVINSTALL_PARAMS_W
    _fields_ = [("cbSize", c_uint32), ("Flags", c_uint32), ("FlagsEx", c_uint32), ("hwndParent", c_uint64),
                ("InstallMsgHandler", c_uint64), ("InstallMsgHandlerContext", c_uint64), ("FileQueue", c_uint64),
                ("ClassInstallReserved", c_uint64), ("Reserved", c_uint32), ("DriverPath", c_uint16 * 260)]


class DriverInfo(Structure):                        # SP_DRVINFO_DATA_V2_W
    _fields_ = [("cbSize", c_uint32), ("DriverType", c_uint32), ("Reserved", c_uint64),
                ("Description", c_uint16 * 256), ("MfgName", c_uint16 * 256), ("ProviderName", c_uint16 * 256),
                ("DriverDate", c_uint32 * 2), ("DriverVersion", c_uint64)]


class DriverDetail(Structure):                      # SP_DRVINFO_DETAIL_DATA_W
    _fields_ = [("cbSize", c_uint32), ("InfDate", c_uint32 * 2), ("CompatIDsOffset", c_uint32),
                ("CompatIDsLength", c_uint32), ("Reserved", c_uint64), ("SectionName", c_uint16 * 256),
                ("InfFileName", c_uint16 * 260), ("DrvDescription", c_uint16 * 256), ("HardwareID", c_uint16 * 1)]


class PropertyChange(Structure):                    # SP_PROPCHANGE_PARAMS
    _fields_ = [("cbSize", c_uint32), ("InstallFunction", c_uint32), ("StateChange", c_uint32),
                ("Scope", c_uint32), ("HwProfile", c_uint32)]


class ExecuteInfo(Structure):                       # SHELLEXECUTEINFOW
    _fields_ = [("cbSize", c_uint32), ("fMask", c_uint32), ("hwnd", c_void_p), ("lpVerb", c_wchar_p),
                ("lpFile", c_wchar_p), ("lpParameters", c_wchar_p), ("lpDirectory", c_wchar_p), ("nShow", c_int32),
                ("hInstApp", c_void_p), ("lpIDList", c_void_p), ("lpClass", c_wchar_p), ("hkeyClass", c_void_p),
                ("dwHotKey", c_uint32), ("hIcon", c_void_p), ("hProcess", c_void_p)]


DIGCF_PRESENT, DIGCF_ALLCLASSES = 0x2, 0x4
SPDRP_HARDWAREID, SPDRP_SERVICE, SPDRP_CLASSGUID = 1, 4, 8
SPDIT_CLASSDRIVER = 1
DI_ENUMSINGLEINF, DI_FLAGSEX_ALLOWEXCLUDEDDRVS = 0x00010000, 0x00000800
DICS_FLAG_GLOBAL, DIREG_DEV, DICS_PROPCHANGE, DIF_PROPERTYCHANGE = 1, 1, 3, 0x12
KEY_READ = 0x20019
INVALID = c_void_p(-1).value


def _library():
    api = ctypes.WinDLL("setupapi", use_last_error=True)
    p, d, i = c_void_p, c_uint32, c_int32
    for name, result, args in (
            ("SetupDiGetClassDevsW", p, [p, c_wchar_p, p, d]),
            ("SetupDiEnumDeviceInfo", i, [p, d, p]),
            ("SetupDiDestroyDeviceInfoList", i, [p]),
            ("SetupDiGetDeviceRegistryPropertyW", i, [p, p, d, p, p, d, p]),
            ("SetupDiSetDeviceRegistryPropertyW", i, [p, p, d, p, d]),
            ("SetupDiGetDeviceInstallParamsW", i, [p, p, p]),
            ("SetupDiSetDeviceInstallParamsW", i, [p, p, p]),
            ("SetupDiBuildDriverInfoList", i, [p, p, d]),
            ("SetupDiEnumDriverInfoW", i, [p, p, d, d, p]),
            ("SetupDiGetDriverInfoDetailW", i, [p, p, p, p, d, p]),
            ("SetupDiCreateDevRegKeyW", p, [p, p, d, d, d, p, c_wchar_p]),
            ("SetupDiOpenDevRegKey", p, [p, p, d, d, d, d]),
            ("SetupDiSetClassInstallParamsW", i, [p, p, p, d]),
            ("SetupDiCallClassInstaller", i, [d, p, p])):
        f = getattr(api, name)
        f.restype, f.argtypes = result, args
    return api


def _check(result):
    if not result or result == INVALID:
        raise CallError(ctypes.get_last_error())
    return result


def _property(api, devices, dev, which):
    """The texts of a property of the device; [] if it has none."""
    buffer = ctypes.create_string_buffer(4096)
    if not api.SetupDiGetDeviceRegistryPropertyW(devices, byref(dev), which, None, buffer, len(buffer), None):
        return []
    return [t for t in buffer.raw.decode("utf-16-le", "replace").split("\0\0")[0].split("\0") if t]


def _radios(api, devices):
    """Each connected radio with the USB ID of Firmware Update mode."""
    n = 0
    while True:
        dev = DevInfo(cbSize=sizeof(DevInfo))
        if not api.SetupDiEnumDeviceInfo(devices, n, byref(dev)):
            return
        n += 1
        if HARDWARE_ID in [t.upper() for t in _property(api, devices, dev, SPDRP_HARDWAREID)]:
            yield dev


def _connected(api):
    return _check(api.SetupDiGetClassDevsW(None, "USB", None, DIGCF_PRESENT | DIGCF_ALLCLASSES))


def _has_interface(api, devices, dev):
    import winreg
    key = api.SetupDiOpenDevRegKey(devices, byref(dev), DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_READ)
    if not key or key == INVALID:
        return False
    with _Key(key) as handle:
        for name in (INTERFACE_VALUE, INTERFACE_VALUE[:-1]):
            try:
                if winreg.QueryValueEx(handle, name)[0]:
                    return True
            except OSError:
                pass
    return False


class _Key:
    """A registry key that Windows opened, closed at the end."""

    def __init__(self, key):
        self.key = key

    def __enter__(self):
        return self.key

    def __exit__(self, *_):
        import winreg
        winreg.CloseKey(self.key)


def _set_interface(api, devices, dev):
    import winreg
    key = _check(api.SetupDiCreateDevRegKeyW(devices, byref(dev), DICS_FLAG_GLOBAL, 0, DIREG_DEV, None, None))
    with _Key(key) as handle:
        winreg.SetValueEx(handle, INTERFACE_VALUE, 0, winreg.REG_MULTI_SZ, [INTERFACE_GUID])


def _is_ready(api, devices, dev):
    service = "".join(_property(api, devices, dev, SPDRP_SERVICE)).lower()
    return service == SERVICE and _has_interface(api, devices, dev)


def _find_driver(api, devices, dev):
    """The general entry of winusb.inf, for this device."""
    group = ctypes.create_string_buffer((USB_DEVICE_CLASS + "\0").encode("utf-16-le"))
    _check(api.SetupDiSetDeviceRegistryPropertyW(devices, byref(dev), SPDRP_CLASSGUID, group,
                                                 2 * (len(USB_DEVICE_CLASS) + 1)))
    params = InstallParams(cbSize=sizeof(InstallParams))
    _check(api.SetupDiGetDeviceInstallParamsW(devices, byref(dev), byref(params)))
    params.Flags |= DI_ENUMSINGLEINF
    params.FlagsEx |= DI_FLAGSEX_ALLOWEXCLUDEDDRVS
    for n, c in enumerate("winusb.inf\0"):
        params.DriverPath[n] = ord(c)
    _check(api.SetupDiSetDeviceInstallParamsW(devices, byref(dev), byref(params)))
    _check(api.SetupDiBuildDriverInfoList(devices, byref(dev), SPDIT_CLASSDRIVER))
    n = 0
    while True:
        driver = DriverInfo(cbSize=sizeof(DriverInfo))
        if not api.SetupDiEnumDriverInfoW(devices, byref(dev), SPDIT_CLASSDRIVER, n, byref(driver)):
            return None
        n += 1
        buffer = ctypes.create_string_buffer(sizeof(DriverDetail) + 4096)
        ctypes.cast(buffer, POINTER(DriverDetail)).contents.cbSize = sizeof(DriverDetail)
        if api.SetupDiGetDriverInfoDetailW(devices, byref(dev), byref(driver), buffer, len(buffer), None):
            ids = buffer.raw[DriverDetail.HardwareID.offset:].decode("utf-16-le", "replace").upper().split("\0")
            if DRIVER_ID in ids:
                return driver


def _restart_device(api, devices, dev):
    change = PropertyChange(8, DIF_PROPERTYCHANGE, DICS_PROPCHANGE, DICS_FLAG_GLOBAL, 0)
    _check(api.SetupDiSetClassInstallParamsW(devices, byref(dev), byref(change), sizeof(change)))
    _check(api.SetupDiCallClassInstaller(DIF_PROPERTYCHANGE, devices, byref(dev)))


def install():
    """The second run, as the administrator. Returns the exit code."""
    api = _library()
    newdev = ctypes.WinDLL("newdev", use_last_error=True)
    newdev.DiInstallDevice.restype = c_int32
    newdev.DiInstallDevice.argtypes = [c_void_p, c_void_p, c_void_p, c_void_p, c_uint32, c_void_p]
    try:
        devices = _connected(api)
        try:
            radios = [dev for dev in _radios(api, devices) if not _is_ready(api, devices, dev)]
            if not radios:
                return OK if list(_radios(api, devices)) else NO_RADIO
            restart = c_int32(0)
            for dev in radios:
                driver = _find_driver(api, devices, dev)
                if driver is None:
                    return NO_DRIVER
                _check(newdev.DiInstallDevice(None, devices, byref(dev), byref(driver), 0, byref(restart)))
                _set_interface(api, devices, dev)
                _restart_device(api, devices, dev)
            return RESTART if restart.value else OK
        finally:
            api.SetupDiDestroyDeviceInfoList(devices)
    except CallError as e:
        return e.code


# -- what the program uses --------------------------------------------------------------

def applies():
    return sys.platform == "win32"


def needed():
    """A radio with the USB ID of Firmware Update mode is connected and libusb cannot use it."""
    if not applies():
        return False
    try:
        api = _library()
        devices = _connected(api)
        try:
            return any(not _is_ready(api, devices, dev) for dev in _radios(api, devices))
        finally:
            api.SetupDiDestroyDeviceInfoList(devices)
    except (CallError, OSError):
        return False


def _as_administrator():
    """Start this program again with COMMAND; Windows asks for the permission. Returns the exit
    code, or None if the operator did not give the permission."""
    import os
    from pathlib import Path
    frozen = getattr(sys, "frozen", False)
    info = ExecuteInfo(cbSize=sizeof(ExecuteInfo), fMask=0x40, lpVerb="runas", lpFile=sys.executable,
                       lpParameters=COMMAND if frozen else "-m s6cps " + COMMAND,
                       lpDirectory=os.path.dirname(sys.executable) if frozen
                       else str(Path(__file__).resolve().parents[2]), nShow=0)
    shell = ctypes.WinDLL("shell32", use_last_error=True)
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.WaitForSingleObject.argtypes = [c_void_p, c_uint32]
    kernel.GetExitCodeProcess.argtypes = [c_void_p, c_void_p]
    kernel.CloseHandle.argtypes = [c_void_p]
    if not shell.ShellExecuteExW(byref(info)):
        code = ctypes.get_last_error()
        if code == ERROR_CANCELLED:
            return None
        raise CallError(code)
    try:
        if kernel.WaitForSingleObject(info.hProcess, 300000) != 0:
            raise SetupError("The setup did not complete in 5 minutes. Close Sentinel6 CPS, then try again.")
        code = c_uint32(0)
        kernel.GetExitCodeProcess(info.hProcess, byref(code))
        return code.value
    finally:
        kernel.CloseHandle(info.hProcess)


def run(start=None, still_needed=needed):
    """Set up the computer. Returns DONE, DONE_RESTART or CANCELED. Raises SetupError; its
    text says what to do."""
    try:
        code = (start or _as_administrator)()
    except (CallError, OSError) as e:
        raise SetupError("The setup did not start (%s)." % e)
    if code is None:
        return CANCELED
    if code == NO_RADIO:
        raise SetupError("No radio in Firmware Update mode is connected. Connect the radio in Firmware Update "
                         "mode, then do the setup again.")
    if code == NO_DRIVER:
        raise SetupError("The WinUSB driver was not found in this Windows.")
    if code == RESTART:
        return DONE_RESTART
    if code != OK:
        raise SetupError("The setup stopped (%s)." % CallError(code))
    if still_needed():
        raise SetupError("Windows did not use the WinUSB driver for the radio. Disconnect the radio and connect it "
                         "again, then do the setup again.")
    return DONE
