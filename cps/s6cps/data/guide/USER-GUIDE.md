# Sentinel6 CPS User Guide

## Introduction

Sentinel6 CPS is the Customer Programming Software (CPS) for radios that have Sentinel6 firmware.

Use Sentinel6 CPS to perform these tasks:

- Read the codeplug from a radio, change it, and write it to the radio.
- Keep a saved codeplug for each fleet and write it to each radio of that fleet.
- Take a backup of a radio and restore the radio from a backup.
- Manage the Encryption Keys of the radios.
- Update the firmware of a radio.

This guide tells you how to use Sentinel6 CPS. It does not tell you how to operate the radio.

### Supported Radios

| Radio | Radio Type |
|---|---|
| TYT MD-UV390 Plus, 5 watt | UV390 5W |
| TYT MD-UV390 Plus, 10 watt | UV390 10W |
| Baofeng DM-32UV | DM32 8W |

The radio must have Sentinel6 firmware.

### Notices in This Guide

| Notice | Meaning |
|---|---|
| **WARNING:** | A person can get an injury, or a radio can become unserviceable. |
| **CAUTION:** | The radio or its data can get damage. |
| **NOTE:** | Other information that you must know. |

### Terms

| Term | Meaning |
|---|---|
| codeplug | All the programmable data of one radio. |
| Saved codeplug | A codeplug in a file. It has the data that is the same for all radios. |
| Radio Profile | The name and the radio type that are saved for one radio. |
| Radio Identity | The Radio ID and the Radio Alias. They are different for each radio. |
| backup | A saved copy of the data in one radio. |
| update package | The file (.s6fw) that holds one firmware release for one radio type. |
| Hardware ID | An identifier that is calculated from the factory data of a radio. It is not the serial number on the label. |
| normal mode | The radio is on and operates. |
| Firmware Update mode | The mode in which the radio accepts firmware. |

## The Window

The window has these parts.

| Part | Use |
|---|---|
| Menu bar | All commands: **File**, **Radio**, **Codeplug**, **View**, **Help**. |
| Toolbar | The commands that you use most: **Read**, **Write**, **Backup**, **Restore From S6 Backup**, **Update Firmware**, **Save Codeplug**. |
| Tree | Selects the view: **Radio**, the groups of the **Settings**, the parts of the **Codeplug**, and **Fleet**. |
| Radio Screen Preview | Under the tree: the selected channel as the radio shows it. |
| Status bar | Displays the connected radio on the left and the source of the codeplug on the right. |

A command that does not apply is dimmed. Example: **Write** is dimmed if no radio is connected.

To see what a command or a field does, hold the pointer on it. A hint is displayed.

### The Views

| View | Contents |
|---|---|
| **Radio** | The connected radio, its Device Information, the Radio Identity, and the progress and result of each operation. |
| **Display**, **Sound**, **Transmit and Receive**, **Scan**, **Time and Location**, **Power and Battery**, **Buttons and Keypad** | One group of the settings of the radio. |
| **Channels** | The channels of the codeplug. |
| **Zones** | The zones and their channels. |
| **Contacts** | The contacts for digital calls. |
| **RX Group Lists** | The lists of contacts that a digital channel receives. |
| **Encryption Keys** | The keys. |
| **Fleet** | One row for each radio that has a Radio Profile. |

### The Status Colors

| Color | Meaning |
|---|---|
| Green | The radio is connected in normal mode and is recognized. |
| Amber | Your attention is necessary. Read the notes in the **Radio** view. |
| Red | There is a failure, or the radio has the wrong firmware. |
| Gray | No radio is connected. |

### The Codeplug in the Window

The window holds one codeplug. The status bar displays its source.

| Text in the status bar | Meaning |
|---|---|
| "Codeplug: Fire Department, revision 3" | The saved codeplug with the name Fire Department is displayed. |
| "Codeplug: Read from radio 1102 (A), not saved" | The codeplug of a radio is displayed. It is not saved. |
| "changes not saved" | You changed the codeplug after it was opened, read or saved. |

## Setting Up a Linux Computer

Perform this procedure one time on each Linux computer. It gives your user account access to the radio.

Sentinel6 CPS for Linux is one file, the AppImage. It has no installation.

**Prerequisites:**
Make sure that the computer has Ubuntu 22.04, Linux Mint 21, Debian 12 or a newer release. Other Linux distributions of the same age or newer are also possible.

**Procedure:**

1. Permit the AppImage to run:
   1. Right-click the AppImage file, then select **Properties**.
   2. Select **Permissions**.
   3. Set the option that permits the file to run as a program.
2. Start the AppImage.
3. Select **Help → Set Up This Computer…**
   If the computer is not set up, the **Radio** view also has the button **Set Up This Computer**.
4. Click **Set Up**.
   The computer asks for your password.
5. Enter your password.
6. If a radio is connected, disconnect the programming cable and connect it again.

**Result:**
A connected radio is displayed in the **Radio** view, in normal mode and in Firmware Update mode.

**NOTE:** The setup writes one file of access rules, **/etc/udev/rules.d/70-sentinel6.rules**. It does not change your user account, and it is not necessary to sign out.

**NOTE:** If the computer cannot show the password window, the commands for a terminal are displayed. Enter them in a terminal.

**NOTE:** In a terminal, this command also permits the AppImage to run: **chmod +x Sentinel6-CPS-*.AppImage**

## Starting on a Windows Computer

Sentinel6 CPS for Windows is one file. It has no installation.

**Prerequisites:**
Make sure that the computer has 64-bit Windows 10 or Windows 11.

**Procedure:**

1. Double-click the file **Sentinel6-CPS-(version).exe**.
2. If Windows displays a warning, select **More info**, then **Run anyway**.

**Result:**
The Sentinel6 CPS window is displayed.

**NOTE:** The warning is displayed because the file has no digital signature. Use only a file from the official Sentinel6 page.

### Setting Up Firmware Update Mode

Perform this procedure one time on each Windows computer, before the first firmware update. It is not necessary for Read and Write.

**Procedure:**

1. Connect the radio in Firmware Update mode.
2. Select **Help → Set Up This Computer…**, then click **Set Up**.
3. When Windows asks for your permission, click **Yes**.

**Result:**
"The computer is set up for the radio." is displayed.

**NOTE:** If you forget this, the update window shows the **Set Up This Computer** button. The update continues after the setup.

## Connecting a Radio

**Prerequisites:**
Make sure that the radio has Sentinel6 firmware.

**Procedure:**

1. Connect the programming cable to the radio and to the computer.
2. Turn on the radio.
3. Select **Radio** in the tree.

**Result:**
"NORMAL MODE" and the Device Information of the radio are displayed. The status bar displays the Radio ID.

**NOTE:** Connect only one radio at a time.

If the radio is not displayed, select **Radio → Refresh** or press F5.

### Connecting a DM32

A DM32 has a programming cable with a USB plug and a plug for the speaker and microphone socket of the radio. The computer sees the cable, also when the radio is off.

- Push the plug fully into the radio.
- While the window is in front, Sentinel6 CPS looks for the radio every 5 seconds.
- If more than one cable is connected, select **Radio → Select Programming Cable…** and select the cable of the radio.

**CAUTION:** Remove the programming cable from the radio before you transmit.

### Device Information

| Field | Meaning |
|---|---|
| **Connection** | The port of the computer that the radio uses. |
| **Mode** | Normal mode or Firmware Update mode. |
| **Firmware Version** | The version of the Sentinel6 firmware in the radio. |
| **Firmware Type** | For a UV390 5W, a UV390 10W or a DM32 8W. |
| **Radio Profile** | The name and the radio type that are saved for this radio. |
| **Hardware ID** | The identifier of this radio. |
| **Firmware Revision** | The revision text that the firmware reports. |
| **Firmware Date** | The date and time at which the firmware was made. |

## Saving a Radio Profile

Saves the name and the radio type of a radio. A radio must have a Radio Profile before a Write, a Restore or a firmware update.

The **Save Radio Profile** window opens by itself when you connect a radio that has no Radio Profile on this computer. Click **Not Now** to do it later. The window opens again at the next connection of the radio. It also opens for a radio with no Radio Profile when you click one of these commands: **Write**, **Restore From S6 Backup…**, **Update Firmware…**, **Restore to OEM Firmware…** or **Write Keys**. When the Radio Profile is saved, the command continues. If you click **Cancel**, nothing is written to the radio.

**Prerequisites:**
Make sure that the radio is connected in normal mode.

**Procedure:**

1. Select **Radio → Save Radio Profile…**, or wait for the window to open.
2. Examine the label on the radio.
3. Click the Radio Type: **UV390 5W**, **UV390 10W** or **DM32 8W**. The radio type that the firmware reports is highlighted. Compare it with the label.
4. Type a Profile Name if you want one, then click **OK**.

**Result:**
The radio has a Radio Profile. The radio is displayed in the **Fleet** view.

**CAUTION:** Select the radio type that is on the label. The radio type controls which firmware is permitted for this radio.

## Changing or Deleting a Radio Profile

Changes the name of a radio, or removes its Radio Profile from this computer.

**Procedure:**

1. Click **Fleet** in the tree.
2. Select the radio in the list.
3. To change the name, click **Edit…** (or double-click the radio). Type the new Profile Name, then click **OK**.
4. To remove the Radio Profile, click **Delete**, then click **Delete** again.

**Result:**
Edit changes only the name. Delete removes only the Radio Profile. The backups, codeplugs and keys of the radio stay on this computer.

**NOTE:** Edit cannot change the Radio Type. To change the Radio Type, delete the Radio Profile, then connect the radio and save its Radio Profile again.

**NOTE:** A Radio Profile cannot be deleted while an installation or a Restore to OEM Firmware of the radio is not complete.

## Reading a Radio

Reads the codeplug from the connected radio and displays it.

**Prerequisites:**
Make sure that the radio is connected in normal mode.

**Procedure:**
Click **Read**.

**Result:**
"Codeplug read from radio 1102 (A)" and the date are displayed. The views of the codeplug display the data of the radio.

**NOTE:** A Read does not save the codeplug and does not write to the radio. To save a copy of the radio, click **Backup**.

If the displayed codeplug has changes that are not saved, a question is displayed before the Read. To continue, click **Read**.

A radio that has no codeplug yet can be read too, for example a radio after the installation of the Sentinel6 firmware. "The radio has no codeplug yet. An empty codeplug is displayed. To give the radio a codeplug, open one and click Write." is displayed.

## Settings

The settings of the radio are in seven groups. Each group is a view under **Settings** in the tree. The option **Also change the radio's settings** is at the top of each view and in the Write window. Both always show the same.

### Radio Identity

The Radio Identity is in the **Radio** view.

| Field | Meaning |
|---|---|
| **Codeplug Display Name** | The name that the radio shows at power-on and in About. A maximum of 21 characters. It is saved with the codeplug. |
| **Radio ID** | The number that identifies this radio in digital calls. |
| **Radio Alias** | The name of the radio. A maximum of 8 characters. |
| **Also change the Radio ID and Alias** | If this option is on, the next Write changes the Radio Identity of the radio. It goes on when you type a Radio ID or a Radio Alias. The option is also in the Write window. |

The Radio ID and the Radio Alias are not saved with the codeplug. The option goes off after each Write and each Read.

**NOTE:** More than one radio can have the same Radio ID, for example the radios of one person. Two radios with the same Radio ID cannot make a private call to each other.

A radio can have no Radio ID. When you save its Radio Profile, the radio gets a random Radio ID from 8000000 to 8999999. The number is never a Radio ID or a contact number that is on this computer. You see the new Radio ID with "(not written)" until the next Write, and that Write asks before it changes the Radio ID.

You can still type any Radio ID here. If the Write changes the Radio ID, it asks first.

Sentinel6 CPS only knows the radios in the Fleet list, and the contacts in the codeplug, the saved codeplugs and the backups on this computer.

### The Settings of the Radio

Some settings are also in the menus of the radio, with the same name or a short form of it. The other settings can be changed only here.

To see what a setting does, hold the pointer on it.

An analog call has no caller ID. On an analog channel, **RX Beep** set to **Talker** beeps when the signal starts or ends.
With **Carrier and Talker**, an analog channel gives only the Carrier beeps.

### Changing a Setting

**Procedure:**

1. Select the group in the tree.
2. Select the new value in the list of the setting.
3. Click **Write**. The Write window opens.
4. Set the option **Also change the radio's settings** to on.
5. Click **Write**.

**Result:**
The radio resets. It has the new settings.

**NOTE:** If the option is off, a Write keeps the settings that the radio has. The option is one option for all seven groups. It goes off after each Write and each Read.

## The Screens of the Radio

The UV390 and the DM32 show the same items, with the same names and colors. All names, numbers and positions in the pictures are examples.

In this guide, the **Menu** key is the left key below the screen. The **Back** key is the right key.

### The Channel Screen

The radio shows this screen when you use the programmed channels.

![The channel screen](pictures/home-day.png)

At the top, from left to right:

| Item | What it tells you |
|---|---|
| **Antenna** | Grey: no signal. Green with a down arrow: the radio receives. Red with an up arrow: the radio transmits. |
| **FM**, **DMR**, **SPDR** or **SPDR+** | The protocol of the channel. See "Radio Protocols". |
| **Arrow between two lines** | One arrowhead: the radio receives and transmits on the same frequency. Two arrowheads: it uses two frequencies, as for a repeater. |
| **Satellite** | **GPS** is on. Green: the radio has a position fix. Grey: it has no position fix. |
| **Battery** | The charge of the battery. |

Below it:

| Item | What it tells you |
|---|---|
| **Large text** | The name of the channel. |
| **Frequency** | The RX Frequency. When you transmit, the TX Frequency in red. |
| **Power** | The Channel Power, for example HI. |
| **Zone name** | The selected zone. |
| **CH 2/16** | The selected channel is number 2 of the 16 channels in the zone. |
| **Bar** | How strong the received signal is. Grey is noise and green is the signal. The marks are S1, S3, S5, S7 and S9. |

More items come at the top when you use their function: a padlock for a locked keypad, a **Z** with an arrow for a scan, **T** for Talkaround and **M** for Monitor.

When you transmit, a key shows that your call is encrypted. A key with a line through it shows that your call is not encrypted.

### The VFO Screen

In VFO mode, you type a frequency on the radio. You do not need a programmed channel.

![The VFO screen](pictures/vfo-day.png)

| Item | What it tells you |
|---|---|
| **VFO** | The radio is in VFO mode. |
| **DIRECT** or **DUPLEX** | DIRECT: the radio receives and transmits on the same frequency. DUPLEX: the difference between the two frequencies. |
| **Large number** | The RX Frequency in MHz. |
| **Line below it** | FM: the tone and the bandwidth. Digital: the Color Code (CC), the Time Slot (TS) and who you call. |
| **STEP** | How much one step of the channel knob changes the frequency. |

To open this screen, press the **Menu** key and select **Radio Setup**, then **VFO**. A button with the function **VFO/Channel Mode** opens it too. See "Buttons and Keypad". To go back to the channel screen, press the **Back** key.

To change the frequency, type its digits or turn the channel knob.

### A Call with a Position

When you receive a digital call, the radio shows who calls. If the caller sends a position, the radio also shows where the caller is.

![A call with a position](pictures/callposition-day.png)

| Item | What it tells you |
|---|---|
| **CALL** or **PRIVATE** | A call to a group, or a Private Call to you. |
| **Key** | A key: the call is encrypted, and the radio decrypts it. A red key with a line through it: the call is not encrypted, or the radio cannot decrypt it. |
| **Large text** | The name of the caller. If the radio does not know the name, it shows the Radio ID here. |
| **ID** | The Radio ID of the caller. |
| **First line below the ID** | The position of the caller, in the **Coordinate Format** that you selected. |
| **Distance**, for example 1.7 km | How far the caller is from you. |
| **Bearing**, for example 315°T NW | The direction from you to the caller. **T** is true north, **M** is magnetic north and **G** is grid north. |

The distance and the bearing need a position fix in both radios. If one of them has none, the radio shows "---".

On an SPDR channel, the radio shows "Location Pending" until the position comes. "Caller: No Fix" means that the radio of the caller has no position fix.

"Radio Protocols" tells when a radio sends its position. You select the units, the **Coordinate Format** and the **Bearing** in the **Time and Location** view.

### Location Info

Location Info shows your own position, your course and your speed. **GPS** must be on.

**Procedure:**

1. Press the **Menu** key.
2. Select **Location Setup**, then **Location Info**.
3. Press the Up key or the Down key to change between the two pages.
4. Press the **Back** key to close Location Info.

Page 1 shows your position:

![Location Info, page 1](pictures/location1-day.png)

| Item | What it tells you |
|---|---|
| **Decimal Degrees** | The **Coordinate Format** of the position. It can also be MGRS, UTM or DMS. |
| **3D Fix** or **2D Fix** | The radio has a position fix. A 2D Fix has no altitude. With "No Fix", the radio does not know its position. |
| **Two large lines** | Your position. |
| **Six characters at the lower left** | Your position as a Maidenhead locator. |
| **+/-** | The accuracy of the position. |
| **Eight bars** | The strongest satellites, with the number of each one. A higher bar is a stronger signal. |

Page 2 shows how you move:

![Location Info, page 2](pictures/location2-day.png)

| Item | What it tells you |
|---|---|
| **Now** | Your course and speed at this moment. When you stop, the course is "---". |
| **Last 5 min** | Your course and speed in a straight line from the place where you were then. The time grows to 30 minutes in steps of 5. |
| **Course** | The direction in which you move. The letter is the same as for a bearing. |
| **Altitude** | Your height above sea level. |
| **Accuracy** | The accuracy of the position. |

In the first 5 minutes, **Last 5 min** shows "---". Without a position fix, all items show "---".

## Buttons and Keypad

The **Buttons and Keypad** view sets what the two side buttons, the # key and the Up/Down keys of the radio do.

Side Button 1 is the upper side button. Side Button 2 is the lower side button.

| Press | Meaning |
|---|---|
| **Short Press** | Press the button and release it. |
| **Long Press** | Press and hold the button. |
| **Hold + Knob** | Hold the side button and turn the channel knob. |

### Functions of a Press

| Function | What the radio does |
|---|---|
| **Unassigned** | The press has no function. The radio gives an error tone. |
| **Monitor** | Opens the squelch while you hold the button. Only for a Long Press of a side button. |
| **Scan On/Off** | Starts or stops the scan. |
| **Talkaround On/Off** | Sets or removes Talkaround. |
| **Display Mode** | Changes between the day display and the night display. |
| **GPS On/Off** | Turns the GPS on or off. |
| **VFO/Channel Mode** | Changes from channel mode to VFO mode, and back. During a scan, the press pauses the scan. |
| **Backlight** | Turns the backlight on or off. A radio with older firmware uses the standard function of the button instead. |
| **Zone Up/Down** | Selects the next zone (Up) or the previous zone (Down). Only for a Short Press of the Up/Down keys. |
| **Squelch Up/Down** | On an analog channel, changes the squelch one step at a time while you hold the key. Only for a Long Press of the Up/Down keys. |

**NOTE:** A long press of the * key always locks the keypad. The PTT button still operates. To unlock, hold the * key for 4 seconds. The # key does its Long Press function on the channel screen and on the VFO screen. With Unassigned, a long press gives an error tone.

### Functions of Hold + Knob

| Function | What the channel knob changes while you hold the button |
|---|---|
| **Unassigned** | The channel, as without the button. |
| **Zone** | The zone. |
| **TX Power** | The Channel Power of the selected channel. |

**NOTE:** A power change on the radio is saved in the channel in the radio. To keep it, Read the radio before you Write. See "What a Write Changes".

### Changing a Button

**Procedure:**

1. Select **Buttons and Keypad** in the tree.
2. Select the function in the list of the press.
3. Click **Write**. The Write window opens.
4. Set the option **Also change the radio's settings** to on.
5. Click **Write**.

**Result:**
The radio resets. The buttons have the new functions.

The functions work on the channel screen and on the VFO screen of the radio. A side button that you hold together with a key does what it did before.

### Standard Functions

A radio that was never programmed with buttons uses these functions.

| Press | Function |
|---|---|
| Side Button 1, Short Press | Scan On/Off |
| Side Button 1, Hold + Knob | TX Power |
| Side Button 2, Long Press | Monitor |
| Up/Down Keys, Short Press | Zone Up/Down |
| Up/Down Keys, Long Press | Squelch Up/Down |
| All other presses | Unassigned |

## Radio Protocols

A radio protocol is how the radio sends your voice. The Sentinel6 firmware has four: FM, DMR, SPDR and SPDR+. You select the protocol of a channel with the **Channel Type** and, for SPDR+, the **SPDR Rate**.

| Use | When |
|---|---|
| **FM** | To talk with analog radios. |
| **DMR** | To talk with DMR radios of other makers. |
| **SPDR** | For a call that is always encrypted. The standard SPDR Rate, 1600, is for a weak signal and for a repeater that other persons use too. |
| **SPDR+** | For an encrypted call with the clearest voice of the SPDR Rates. The signal must be good and both time slots must be free. |

Each part below has a picture of one call. All pictures start when the radio starts to transmit, and all have the same time line. Each small block is 0.06 seconds.

In all four protocols, wait for the talk permit tone, and then talk. When you release the PTT button, the microphone goes off immediately.

### FM

FM is analog voice. The radio transmits all the time while you talk. All analog radios on the frequency can receive the call.

![FM](pictures/fm-day.png)

| Part | What it does |
|---|---|
| **Signal** | The radio transmits. The microphone is off, so the other radios receive silence. |
| **Voice** | Your voice. |
| **TX Tone** | A CTCSS tone or a DCS code below your voice, if the channel has one. It opens the speakers of the radios that wait for it. |

A tone or a code only selects which calls you hear. It does not encrypt the voice.

| Channel setting | For FM |
|---|---|
| **RX Frequency**, **TX Frequency** | The same frequency for a call from radio to radio. Two different frequencies for a repeater. |
| **Bandwidth** | The same in all the radios: 12.5 or 25 kHz. |
| **TX Tone** | The tone that the repeater or the other radios wait for. |
| **RX Tone** | The tone that the other radios or the repeater send. With None, you hear all signals on the frequency. |
| **Squelch** | How strong a signal must be to open the speaker. |

### DMR

DMR is digital voice that radios of many makers use. One frequency has two time slots, and a call uses one of them. The radio shows who calls. A channel with a key encrypts the voice.

![DMR](pictures/dmr-day.png)

| Part | What it does |
|---|---|
| **Call** | Tells the other radios who calls and who is called. |
| **Key** | Only on a channel with a key. Tells the other radios how to start the decryption. It does not contain your key. |
| **Silent voice** | Voice blocks without sound, while the microphone is off. |
| **Voice** | Your voice. On a channel with a key, it is encrypted. |
| **End** | Tells the other radios that the voice is completed. |

On a channel without a key there is no **Key** block. The voice blocks then start 0.06 seconds sooner. The microphone goes on at the same time.

If **GPS** is on and **Send Position on DMR** is on, the radio sends your position when you transmit on a DMR channel. The position has no block of its own: it goes out together with the voice. This position is not encrypted, also on a channel with a key. To keep your position private on DMR, set **Send Position on DMR** to off.

| Channel setting | For DMR |
|---|---|
| **Color Code** | The same as the repeater or the other radios. |
| **Time Slot** | The same in all the radios: 1 or 2. |
| **Contact** | Who you call: a talkgroup (Group Call), one person (Private Call) or All Call. |
| **RX Group List** | More talkgroups that you hear on this channel. |
| **Encryption** | Off, or a key. All the radios must have the same key in the same key number. |

### SPDR

SPDR (Secure Private Digital Radio) is the private digital voice mode of the Sentinel6 firmware. It is always encrypted, so an SPDR channel must have a key. A radio can receive it only if its firmware has SPDR. The source is published, so other firmware can add it.

![SPDR](pictures/spdr-day.png)

| Part | What it does |
|---|---|
| **Call** | Tells the other radios who calls and who is called. It is encrypted. |
| **Key** | Tells the other radios how to start the decryption. It does not contain your key. |
| **Location** | Your position, encrypted. It is sent before the voice and again after the voice. |
| **Voice** | Your voice, encrypted. |
| **End** | Tells the other radios that the voice is completed. |

The radio sends **Call** and **Key** more than once. If a radio misses one of them, it can still open the call.

If GPS is off, the radio sends **Call** and **Key** again in the place of the first **Location**. The start takes the same time. The last **Location** is not sent.

| Channel setting | For SPDR |
|---|---|
| **Encryption** | Key 1 to Key 12. All the radios must have the same key. |
| **SPDR Rate** | The voice data rate, in bits per second: 2400, 1600 or 1200. The standard is 1600. It sets only how the radio sends. A radio plays all the rates. |
| **Color Code**, **Time Slot**, **Contact**, **RX Group List** | The same as for DMR. |

Do not use SPDR or SPDR+ on a repeater that is linked to other repeaters.

### SPDR+

SPDR+ is SPDR at the **SPDR Rate** 3200. It has the clearest voice of the four rates. The radio shows the badge **SPDR+** for the channel. A call uses both time slots at the same time.

![SPDR+](pictures/spdrplus-day.png)

Time Slot 2 has the voice. Time Slot 1 has one more part:

| Part | What it does |
|---|---|
| **Repair** | Lets the other radio repair the voice after a short loss of signal. It comes approximately a quarter of a second after its voice, so one short loss does not damage both. |

That is why the other person hears the voice a quarter of a second later than with SPDR.

| Channel setting | For SPDR+ |
|---|---|
| **SPDR Rate** | 3200. |
| **Time Slot** | None: the call uses both. If one of them is in use, the radio displays "Channel Busy" and does not transmit. |
| **Admit Criteria** | Both time slots must be free, whatever you select here. |
| All other settings | The same as for SPDR. |

A repeater carries only this call until it ends.

### What Each One Can Do

| | FM | DMR | SPDR | SPDR+ |
|---|---|---|---|---|
| **Encryption** | No | Yes, if you select a key | Always | Always |
| **Group Calls and Private Calls** | No | Yes | Yes | Yes |
| **Shows who calls** | No | Yes | Yes | Yes |
| **Location in the call** | No | Yes | Yes | Yes |
| **Location encrypted** | - | No | Yes | Yes |
| **Works through a DMR repeater** | No | Yes | Yes | Yes |
| **Time slots in use** | - | One | One | Both |
| **Two calls on one repeater** | No | Yes | Yes | No |
| **You can join a call late** | Yes | Yes | Yes | Yes |
| **Battery use when you talk** | Higher | Lower | Lower | Higher |
| **Works with radios of other makers** | Yes | Yes | Only if they have SPDR | Only if they have SPDR |

The location is in the call only if **GPS** is on.

FM and SPDR+ transmit all the time while you talk. DMR and SPDR transmit in one of two time slots, so approximately half of the time. That is why their battery use is lower.

## Channels

The **Channels** view displays one row for each channel.

### Adding a Channel

**Procedure:**

1. Select **Channels** in the tree.
2. Select a channel that is almost the same as the new channel.
3. Click **Add**.
   The channel form opens with a copy of the selected channel.
4. Enter the Channel Name and change the fields.
5. Click **OK**.

### Changing a Channel

**Procedure:**

1. Select the channel.
2. Click **Edit**.
3. Change the fields.
4. Click **OK**.

### Deleting a Channel

**Procedure:**

1. Select the channel.
2. Click **Delete**.
   A question is displayed. It tells you where the channel is used.
3. Click **Delete**.

**NOTE:** A deleted channel is also removed from the zones that contain it.

### Duplicating Channels

**Procedure:**

1. Select one or more channels. To select more than one channel, hold Ctrl or Shift and click.
2. Select **Codeplug → Duplicate**, or press Ctrl+D.
   Each copy gets the next free channel number. A name that ends in a number gets the next free number, for example Rptr 1 → Rptr 2. Other names get " 2".
3. The copies are selected. To make more copies, press Ctrl+D again.

**NOTE:** A copy is not in a zone. To add copies to a zone, right-click them and point to **Add to Zone**.

### Sorting the Channel List

Click a column heading: **No.**, **Name**, **Type**, **RX (MHz)** or **TX (MHz)**. A second click sorts in the other direction. A third click, or a click on **No.**, shows the channels in channel number order again.

A sort changes only the display. The channel numbers do not change. To make the sorted order the channel numbers, right-click a channel and click **Renumber in This Order**. The zones keep the same channels.

### Moving Channels

The channel number is the place of the channel in the list. To move channels, the list must be in channel number order.

- Drag the channels by their **No.** cell to the new place. A line shows where they go.
- Or select the channels and press Ctrl+Up or Ctrl+Down. You can also right-click and click **Move Up** or **Move Down**.

The channels between the old place and the new place get new numbers. The zones and P1 keep the same channels.

### Channel Fields

| Field | Meaning |
|---|---|
| **Channel Name** | The name on the display of the radio. A maximum of 16 characters. |
| **Channel Type** | FM (analog), DMR (digital) or SPDR. See "Radio Protocols". |
| **RX Frequency (MHz)** | The frequency on which the radio receives. |
| **TX Frequency (MHz)** | The frequency on which the radio transmits. |
| **Bandwidth (kHz)** | 12.5 or 25. For an analog channel. |
| **RX Tone** | The CTCSS frequency or DCS code that opens the speaker. For an analog channel. |
| **TX Tone** | The CTCSS frequency or DCS code that the radio transmits. For an analog channel. |
| **Color Code** | The Color Code of the repeater or of the other radios. For a digital or SPDR channel. |
| **Time Slot** | 1 or 2. For a digital or SPDR channel. An SPDR channel at 3200 uses both time slots, so it does not have this field. |
| **Contact** | The contact that the radio calls when you press the PTT button. For a digital or SPDR channel. |
| **RX Group List** | The list of contacts that the channel receives. For a digital or SPDR channel. |
| **Encryption** | Off, or Key 1 to Key 12. For a digital channel. An SPDR channel must have a key, Key 1 to Key 12. |
| **SPDR Rate** | 3200, 2400, 1600 or 1200. The voice data rate of an SPDR channel, in bits per second. The standard is 1600. See "Radio Protocols". |
| **RX Only** | If this option is on, the radio does not transmit on this channel. |
| **Talkaround** | The channel transmits on its RX frequency. The TX frequency stays in the codeplug. |
| **Admit Criteria** | When the radio can transmit on this channel. See "Admit Criteria" below. |
| **Channel Power** | The transmit power of this channel: V-LO (50 mW), LO (500 mW), MED (2 W) or HI (5 W). A 10 W radio also has V-HI (10 W). |
| **Squelch** | From Radio, or one squelch level for this channel. |
| **Time-Out Timer** | The maximum time of one transmission. On an SPDR channel: 15 s to 1425 s. |
| **Zone Scan Skip** | A scan of the zone does not stop on this channel. |

Select a tone from the list, for example "CTCSS 88.5 Hz" or "DCS 065N". N is normal and I is inverted. Select "None" for no tone.

To change one field of a channel, click it in the list. Select a value, or type it and press Enter. Press Esc to keep the value. To open all the fields of the channel, double-click the channel or click **Edit**.

At the bottom of the left column, **Radio Screen Preview** shows the selected channel as the radio shows it: the name, the frequency, the mode, the Channel Power and the zone. It changes when you change the channel. The signal, the battery and calls are not shown.

The radio can tune 127 MHz to 178 MHz, 190 MHz to 282 MHz and 380 MHz to 564 MHz. A frequency out of these bands is not accepted. The radio is made for 136 MHz to 174 MHz and 400 MHz to 480 MHz. Out of these two bands, it transmits with less power and receives less well.

### Admit Criteria

The Admit Criteria of a channel controls if the radio transmits when the channel is in use.

| Value | The radio transmits |
|---|---|
| **Always** | At any time. For SPDR+, both time slots must be free. |
| **Channel Free** | Only when there is no signal on the channel. |
| **Color Code Free** | Only when there is no call with the Color Code of the channel. For a digital channel. |

If the channel is busy, the radio gives a low tone, displays "Channel Busy", and does not transmit. Release the PTT button and press it again when the channel is free.

**NOTE:** If two persons press the PTT button at the same moment, the two radios transmit.

## Importing Channels

Adds channels from a channel list file to the codeplug. The file can come from RepeaterBook or from CHIRP, in the CSV format.

**Prerequisites:**
Save the channel list file on this computer.

**Procedure:**

1. Select **Channels** in the tree.
2. Click **Import Channels**.
3. Select the channel list file.
   The channels of the file are displayed. A line that cannot be imported has a note.
4. Clear the check box of each channel that you do not want.
5. If necessary, change a Channel Name.
6. Enter the Zone Name for the new channels.
7. Click **Import**.

**Result:**
The channels are added to the codeplug, and a new zone contains them.

These lines of a file are not imported:

- A channel on a frequency that is out of the bands of the radio.
- A channel that is in the codeplug already.
- A channel with a mode that the radio does not have.

An imported digital channel has the Admit Criteria Color Code Free. An imported analog channel has Always.

**NOTE:** An imported channel has the top Channel Power and uses the squelch of the radio. Examine each imported channel before you write the codeplug.

## Zones

A zone is a group of channels. On the radio, you select a zone and then a channel of that zone.

### Adding a Zone

**Procedure:**

1. Select **Zones** in the tree.
2. Click **Add**.
3. Enter the Zone Name.
4. In **Available Channels**, select one or more channels. To select more than one, hold Ctrl or Shift.
5. Click **Add →**. The channels go to the end of **In This Zone**.
6. To change the sequence, select channels in **In This Zone** and click **Move Up** or **Move Down**.
7. Click **OK**.

To find a channel, type a part of its name or the start of its RX frequency in the search box. A channel that is in the zone is not in **Available Channels**. A double-click moves a channel to the other list. To remove channels, select them in **In This Zone** and click **← Remove**.

| Key | Function |
|---|---|
| Ctrl+F | Go to the search box |
| Enter | Add the selected channels |
| Delete | Remove the selected channels |
| Ctrl+Up, Ctrl+Down | Move the selected channels |
| Ctrl+A | Select all channels in the list |

A zone has a maximum of 32 channels, and a codeplug has a maximum of 16 zones. One channel can be in more than one zone. If a zone does not have room for all the selected channels, no channel is added.

### Adding Channels to a Zone from the Channel List

**Procedure:**

1. Select **Channels** in the tree.
2. Select one or more channels.
3. Right-click a selected channel, or press Shift+F10.
4. Point to **Add to Zone** and click the zone. To put the channels in a new zone, click **New Zone…** and enter the Zone Name.

**Result:**
The channels go to the end of the zone. A channel that is in the zone already is not added again.

To change a zone, select it and click **Edit**. To delete a zone, select it and click **Delete**. The channels of a deleted zone stay in the codeplug.

### Zone Scan Priority

During a scan of a zone, the radio checks the priority channel of the zone, P1, between the other channels.

**Procedure:**

1. Select **Zones** in the tree.
2. Select the zone and click **Edit**.
3. In **P1**, select a channel of the zone, **Selected Channel** or **None**.
4. In **Priority Sample Time**, select how often the radio checks P1 while scan stays on a call on another channel.
5. Click **OK**.

**Selected Channel** is the channel that is selected when scan starts. A new zone has P1 **Selected Channel** and a Priority Sample Time of 2 s.

The **P1** column of the zone list shows the priority channel of each zone.

A channel can leave a zone, or be deleted, while it is P1 of that zone. Then P1 goes back to **Selected Channel**. The status bar says so.

## Contacts

A contact is the address of a digital call.

| Field | Meaning |
|---|---|
| **Contact Name** | The name on the display of the radio. A maximum of 15 characters. |
| **Call Type** | Group Call, Private Call or All Call. |
| **Call ID** | The number of the talkgroup, or the Radio ID of the other radio. |

To add, change or delete a contact, select **Contacts** in the tree and click **Add**, **Edit** or **Delete**.

**NOTE:** Before a contact is deleted, a question tells you where the contact is used. Read it before you click **Delete**.

## RX Group Lists

Each digital channel has a Contact: the talkgroup or person you call when you press PTT. An RX Group List adds more talkgroups for the channel to hear. The radio plays only calls to the Contact and to the talkgroups in the list. All Calls and private calls to this radio always play. With no RX Group List (None), the channel hears only its Contact.

To add, change or delete a list, select **RX Group Lists** in the tree and click **Add**, **Edit** or **Delete**.

In the RX Group List dialog, select contacts in **Available Contacts** and click **Add →**. The search box finds a part of the Contact Name or the start of the Call ID. The other buttons and keys are the same as in the zone dialog (see Adding a Zone). An RX Group List has a maximum of 32 contacts.

## Writing a Radio

Writes the displayed codeplug to the connected radio.

**Prerequisites:**

- Make sure that the radio is connected in normal mode.
- If the radio has no Radio Profile, the **Save Radio Profile** window opens first. See "Saving a Radio Profile".
- Make sure that the displayed codeplug is the codeplug that you want in the radio.

**Procedure:**

1. Click **Write**.
   The Write window opens. Step 1, **Confirm**, shows the radio and what the Write does. If the Write changes the Radio ID, it shows that too.
   Turn on what you want to change too:
   - **Also change the radio's settings**: display, sound, buttons and other settings.
   - **Also change the Radio ID and Alias**: this is on if you changed one of them. To change them, go to the **Radio** view.
2. Click **Write**. To stop, click **Cancel**. Nothing is written to the radio.
   If you opened or saved this codeplug and then changed it, the changes are saved first, as the next revision. A codeplug from a Read is not saved.

**Result:**
The radio resets. "Write successful and verified" is displayed.

**CAUTION:** Do not disconnect the programming cable during a write.

The window shows these steps:

| Step | What occurs |
|---|---|
| Confirm | You read what the Write does, then click **Write**. |
| Check | The radio, its Radio Type and its firmware are checked. |
| Read | The codeplug of the radio is read. |
| Compare | The codeplug is compared with the radio. The parts that are different are read again. |
| Write | Only the parts that are different are written and read back. |
| Reset | The radio resets. |
| Verification | The codeplug of the radio is read again and compared with the displayed codeplug. On a DM32, only the parts that were written are read. |
| Set Clock | The radio's clock is set from this computer's clock (only with **Set Clock at Write**). |

A step that did not run shows "–". A step that failed shows "✗".

If the radio and the displayed codeplug are identical, no data is written to the radio.

### What a Write Changes

| Data | Changed by a Write |
|---|---|
| Channels, Zones, Contacts, RX Group Lists | Yes |
| Settings | Only if the option **Also change the radio's settings** is on |
| Radio ID and Radio Alias | Only if its option is on |
| Encryption Keys | No. Use **Write Keys**. |
| Magnetic model | Only if the radio has none or an older one. See "The Magnetic Model". |
| Calibration | No. Calibration is never written. |
| Firmware | No. Use **Update Firmware**. |

**NOTE:** A Write takes no backup. To save a copy of the radio before a Write, click **Backup** first.

**NOTE:** You can change channel settings on the radio (Channel Setup), for example the frequencies, the tones, Channel Power and Talkaround. The radio saves the change in the channel. A Write sends the channels of the displayed codeplug and replaces those changes. To keep them, Read the radio before you Write.

## Saved Codeplugs

A saved codeplug is a file with the Channels, Zones, Contacts, RX Group Lists and settings. Use it to give each radio of a fleet the same data.

A saved codeplug does not contain the Radio ID, the Radio Alias or the Encryption Keys. Those belong to one radio. Only a Backup keeps them: a Backup is a full copy of one radio.

You can have more than one saved codeplug, for example one for each fleet. Each saved codeplug has a name and is one file. The Codeplug Name is the name of its file.

Each **Save Codeplug** makes the next revision of the open file. The revision before it is kept on this computer.

The status bar displays the name and the revision of the open file.

### Making a New Codeplug

Makes a codeplug with no radio: the default codeplug. The CPS also opens the default codeplug when it starts. To work on a saved codeplug, select **File → Open Codeplug…**.

**Zone 1, GMRS/FRS** (FM)

| Channel | RX Frequency | TX Frequency | Other settings |
|---|---|---|---|
| GMRS 1 to GMRS 7 | 462.56250 to 462.71250 MHz | Same as RX | 25 kHz, MED (2 W) |
| GMRS 8 to GMRS 14 | 467.56250 to 467.71250 MHz | Same as RX | 12.5 kHz, LO (500 mW) |
| GMRS 15 to GMRS 22 | 462.55000 to 462.72500 MHz | Same as RX | 25 kHz, MED (2 W) |
| GMRS RPT 15 to GMRS RPT 22 | 462.55000 to 462.72500 MHz | RX + 5 MHz | 25 kHz, top Channel Power, RX Tone and TX Tone CTCSS 141.3 |

**Zone 2, MURS** (FM, MED (2 W))

| Channel | Frequency | Other settings |
|---|---|---|
| MURS 1, MURS 2, MURS 3 | 151.82000, 151.88000, 151.94000 MHz | 12.5 kHz |
| MURS 4, MURS 5 | 154.57000, 154.60000 MHz | 25 kHz |

**Zone 3, HAM** (top Channel Power)

| Channel | Channel Type | Frequency | Other settings |
|---|---|---|---|
| 2M CALL | FM | 146.52000 MHz | 25 kHz |
| 2M SPX 146.550 | FM | 146.55000 MHz | 25 kHz |
| 70CM CALL | FM | 446.00000 MHz | 25 kHz |
| 70CM SPX 446.025 | FM | 446.02500 MHz | 25 kHz |
| DMR SPX 441.000, 446.500, 446.075, 145.790 | DMR | 441.00000, 446.50000, 446.07500, 145.79000 MHz | Color Code 1, Time Slot 1, Contact Simplex 99, RX Group List Simplex, no encryption |

**Zone 4, NOAA** (FM, 25 kHz, RX Only)

| Channel | Frequency |
|---|---|
| NOAA WX1 to NOAA WX7 | 162.55000, 162.40000, 162.47500, 162.42500, 162.45000, 162.50000, 162.52500 MHz |

The default codeplug has 4 zones and 50 channels. The GMRS RPT channels use the GMRS repeaters, with RX Tone and TX Tone CTCSS 141.3. Contact "Simplex 99" is a Group Call to TG 99. RX Group List "Simplex" has that contact. The NOAA channels are RX Only.

**Procedure:**

1. Select **File → New Codeplug**, or press Ctrl+N.
2. Change the channels, zones, contacts and RX group lists for your use.
3. Select **File → Save Codeplug As…** and enter a file name.

**Result:**
The new codeplug is displayed. It is not saved until you save it.

**CAUTION:** Change the frequencies before you write the codeplug to a radio. Transmit only on frequencies that you have permission to use.

### Importing a TYT Codeplug

Makes a new codeplug from a file of the TYT CPS, so that you do not have to enter it again. The file must be for the UV390 and end in .rdt.

**Procedure:**

1. Select **File → Import TYT Codeplug…**
2. Select the file of the TYT CPS.
   A window tells you what was imported and what was left out.
3. Click **OK**.
4. Check the codeplug and change it where necessary.
5. Select **File → Save Codeplug As…** and enter a file name.

**Result:**
The codeplug is displayed. The file of the TYT CPS and the radio are not changed.

**What is imported**

| In the TYT CPS | In Sentinel6 CPS |
|---|---|
| Channels | Channels. The power Low is LO, Middle is MED and High is the highest power of the radio. |
| Zones | Zones. List A and list B of a zone become one list. A zone with more than 32 channels becomes more than one zone. |
| Contacts and RX group lists | Contacts and RX Group Lists |
| Radio ID and Radio Name | Radio ID and Radio Alias. A Write changes them in the radio only if you turn on **Also change the Radio ID and Alias**. |
| Intro screen text, backlight time, LEDs, talk permit tone, side buttons | The same settings, where the radio has them. All other settings say **From Radio**: a Write does not change them. |

**What is not imported**

Encryption keys are never read from the file. A channel that had encryption is imported with encryption off, and the window names it. To encrypt it again, select a key in the channel.

Scan lists are not imported. Sentinel6 firmware scans the channels of a zone. To leave a channel out of the scan, turn on **Zone Scan Skip** in the channel.

Text messages, squelch levels, VOX, DTMF, emergency and quick-dial settings are not imported.

**CAUTION:** Check each channel that had encryption before you transmit. Until you select a key, others can hear you.

### Saving a New Codeplug

**Procedure:**

1. Select **File → Save Codeplug As…**
2. Enter the file name. It is the Codeplug Name, for example the name of the fleet.
3. Click **Save**.

**Result:**
The displayed codeplug becomes revision 1 of the new file. The new file is the open file.

If you pick a codeplug that you saved before, this becomes its next revision. The older ones are kept.

You can also save to another folder, like a USB drive. That makes a copy. You keep working on the one on this computer.

### Saving the Open Codeplug

**Procedure:**
Click **Save Codeplug**, or press Ctrl+S.

**Result:**
The displayed codeplug becomes the next revision of the open file.

**CAUTION:** **Save Codeplug** changes the open file. To keep the open file as it is, use **Save Codeplug As…**

### Opening a Saved Codeplug

**Procedure:**

1. Select **File → Open Codeplug…**, or press Ctrl+O.
2. Select the file.

**Result:**
The saved codeplug is displayed. It is the open file.

**NOTE:** The files are in the folder **templates** of the data folder. To use a saved codeplug on a different computer, copy its file.

If you open a file from a different folder, the file is copied into the folder **templates**. The copy is the open file.

If the displayed codeplug did not come from the open file, **Save Codeplug** shows a question first.

### Discarding Changes

**Procedure:**
Select **File → Discard Changes**.

**Result:**
The codeplug is the same as when it was opened, read or saved.

### Saving the First Codeplug

**Procedure:**

1. Connect the radio that has the best codeplug.
2. Click **Read**.
3. Change the codeplug, if necessary.
4. Click **Save Codeplug**.

## Programming a Fleet

Use this procedure to give all radios the same saved codeplug.

**Prerequisites:**
Make sure that each radio has a Radio Profile.

**Procedure:**

1. Select **File → Open Codeplug…** and select the saved codeplug of the fleet.
2. Connect the first radio and turn it on.
3. Click **Write**.
4. Wait until "Write successful and verified" is displayed.
5. Disconnect the radio.
6. Perform steps 2 to 5 again for each radio.

**Result:**
The **Fleet** view displays the name and the revision of the saved codeplug for each radio.

**NOTE:** The Radio ID and the Radio Alias of each radio stay as they are.

## Taking a Backup

Reads the radio 2 times, compares the 2 copies, and saves a backup on this computer.

**Prerequisites:**
Make sure that the radio is connected in normal mode.

**Procedure:**
Click **Backup**.

**Result:**
"Backup verified. The codeplug was read 2 times, and the copies are identical." is displayed.

A Backup does not write to the radio.

**CAUTION:** A backup contains the Encryption Keys of the radio. Keep the backups in a safe place. Do not send a backup to a person who must not have the keys.

## Restoring From an S6 Backup

Writes a Sentinel6 backup to the radio that it came from. The radio keeps the Sentinel6 firmware.

**Prerequisites:**

- Make sure that the radio is connected in normal mode.
- Make sure that there is a backup of this radio.

**Procedure:**

1. Click **Restore From S6 Backup**.
2. Select the required backup. The newest backup is first.
3. Click **Select**.
   The question displays how much of the radio the Restore changes.
4. Click **Restore**.
   A backup of the radio is taken, and then the data is written.

**Result:**
The radio resets. "Restore successful and verified" is displayed.

**CAUTION:** Do not disconnect the programming cable. Do not turn off the radio.

**NOTE:** A backup can be restored only to the radio that it came from. To give a different radio the same data, use a saved codeplug.

## Setting the Clock of the Radio

**Set Clock at Write** sets the radio's clock from this computer's clock each time you write to the radio.

To set or remove the option, select **Radio → Set Clock at Write**.
The option is on when you start Sentinel6 CPS for the first time. Your selection stays for the next start.

With the option on, the time is sent at the end of a Write or a Restore. One of these lines is displayed after the result:

| Line | Meaning |
|---|---|
| "The radio's clock was set to this computer's time." | The radio showed the new time. |
| "This computer's time was sent to the radio." | The time was sent. The firmware in this radio does not show its time to Sentinel6 CPS. |
| "The radio's clock was not set. The radio shows a different time." | The radio did not take the time. Click **Write** again. |
| "The radio's clock was not set. The radio did not answer." | Make sure that the programming cable is connected. Click **Write** again. |
| "The radio's clock was not set. This computer's clock shows a wrong date." | Set the clock of this computer. Click **Write** again. |

A line about the clock does not change the result of the Write or the Restore.

**NOTE:** The time zone of this computer has no effect. The radio keeps its time in UTC.

## The Magnetic Model

The radio uses the World Magnetic Model to show magnetic bearings. The model comes with Sentinel6 CPS, and a Write sends it to a radio that has none or an older one. A new model is published every five years.

**Procedure:**

1. Select **Help → Check for a Newer Magnetic Model**.
   Sentinel6 CPS looks for a newer model on the Internet.
2. If this computer has no Internet, click **Select File…** and select the model file.

**Result:**
The window tells you if there is a newer model. The next Write sends it to the radio.

When the model is too old, a question is displayed at the start of Sentinel6 CPS. Click **Get Model** to look for a newer one, or **Not Now** to do it later.

## USB PTT and Battery

Select **Radio → Debug → USB PTT and Battery…**. The radio must be connected in normal mode, with firmware 1.3.43 or later. The window shows the Radio ID and the Radio Profile of the radio.

**USB PTT** shows if USB PTT is on or off. When USB PTT is on, a program on the computer can make the radio transmit through the programming cable. The radio shows an amber U while it is on. Click **Turn On** or **Turn Off**. Turn On asks first. The setting stays on the radio until you turn it off. Sentinel6 CPS cannot make the radio transmit.

**Read Battery** shows the battery report of the radio: the Voltage, the Battery percent, the Low Battery level, Transmitting, the Calibration and the Time Since Power-Up. Hold the pointer on the voltage to see the raw values.

## Encryption Keys

The **Encryption Keys** view has the keys of the radios. A radio has 12 keys: Key 1 to Key 12.
Each encrypted channel names its key: see **Encryption** in the channel fields.

| Term | Meaning |
|---|---|
| **Key** | The number of the key, 1 to 12. |
| **Key Value** | The secret value: 64 hexadecimal characters (AES-256). |
| **Check Value** | 12 characters that identify a key and do not show its value. |
| **Key Alias** | A name for the key. A maximum of 16 characters. |

Two radios can talk with encryption only if they have the same Key Value in the same key number.

**CAUTION:** Key Values are displayed only when **Show Key Values** is on. Do not show them where other persons can read them, and do not send pictures of the list with the values displayed.

To change one field of a key, click it in the list. Select a value, or type it and press Enter. Press Esc to keep the value. The Key Value can be changed only when **Show Key Values** is on. To open all the fields of the key, double-click the key or click **Edit**.

### Adding a Key

**Procedure:**

1. Select **Encryption Keys** in the tree.
2. Click **Add**.
3. Select the Key number and enter the Key Alias.
4. Enter the Key Value, or click **Generate**.
5. Click **OK**.

### Reading the Keys of a Radio

**Procedure:**
Click **Read Keys**.

**Result:**
The keys of the radio are displayed. The keys are not saved.

### Writing the Keys to a Radio

**Procedure:**
Click **Write Keys**.
The write starts immediately.

**Result:**
"Write Keys successful and verified" is displayed. The radio then has only the keys in the list.

### Exporting the Keys

Saves the keys in a file (.s6keys). The file is encrypted with a passphrase.

**Procedure:**

1. Click **Export Keys**.
2. Enter the name of the file.
3. Enter a passphrase with a minimum of 10 characters.

**CAUTION:** If you lose the passphrase, the file cannot be opened. There is no procedure to get the passphrase back.

### Importing the Keys

**Procedure:**

1. Click **Import Keys**.
2. Select the file (.s6keys).
3. Enter the passphrase of the file.

**Result:**
The keys of the file are displayed.

**NOTE:** The keys are not kept on this computer when you close Sentinel6 CPS. Export the keys before you close it.

## The Firmware List

**Update Firmware** and **Recover** show the firmware list. You select the firmware in this list.

| Column | Meaning |
|---|---|
| Firmware Version | The version of the firmware. "(on the radio)" marks the firmware that the connected radio has. "(test)" marks a test firmware. |
| Radio Type | UV390 5W, UV390 10W or DM32 8W. |
| Date | The date and time of the firmware. |
| Source | Included: the firmware came with the software. Added: you got it or imported it. |

For a connected radio, the list has only the firmware for its Radio Type. The newest firmware is first.

### Getting New Firmware

1. Click **Check for New Firmware**.
   The new firmware from Sentinel6 Systems is displayed.
2. Click **Get Firmware**.
   The firmware goes into the list.

**NOTE:** Sentinel6 CPS uses the Internet only when you click a button for it: here, for the voice codec file, for the magnetic model and for a new version of Sentinel6 CPS. Each file is examined before it goes into the list: a file that is damaged or changed is refused.

### Where New Files Come From

New firmware and new versions of Sentinel6 CPS come from GitHub. The web address is in the file **firmware-sources.txt** (see Files on This Computer).

A file is used only if Sentinel6 Systems signed it.

You can change the address, or add your own, in a text editor. Each line has one web address, and they are tried in order. To get the first list again, delete the file.

### Importing Firmware from a File

1. Click **Import Firmware…**
2. Select the update package (.s6fw).
   The firmware goes into the list.

**NOTE:** Firmware that you get or import is kept in the folder **firmware** (see Files on This Computer).

### Removing Firmware from the List

1. Click the red trash can on the row of the firmware.
2. Click **Remove from List**.
   The firmware goes out of the list.

This does not change the radio or the file you imported.

To put the firmware in the list again, import the file again or click **Check for New Firmware**.

**NOTE:** Firmware with the Source "Included" has no trash can. It stays in the list.

## Updating the Firmware

Writes firmware from the firmware list to the radio. The codeplug stays.

**Prerequisites:**

- Make sure that the radio is connected in normal mode.
- Make sure that the radio has a Radio Profile.

**Procedure:**

1. Click **Update Firmware**.
   The firmware list is displayed.
2. Select the firmware, then click **Select**.
   If the voice codec file is not on this computer, a question is displayed. Refer to The Voice Codec File.
   The Update Firmware window opens. Step 1, **Confirm**, shows the firmware on the radio and the firmware of the update.
3. Click **Update**. To stop, click **Cancel**. Nothing is sent to the radio.
   A backup is taken automatically.
4. Put the radio in Firmware Update mode when the instruction is displayed:
   1. Turn off the radio.
   2. Press and hold the PTT button and the top side button.
   3. Turn on the radio. The LED blinks green and red.
   4. Release the buttons.
5. Wait until the firmware is written.
6. Start the radio in normal mode when the instruction is displayed:
   1. Turn off the radio.
   2. Turn on the radio.

**Result:**
"Update successful and verified" is displayed. The codeplug is compared with the backup from before the update.

The update process takes approximately 2 minutes.

**For a DM32**, steps 4 and 6 are different:

- In step 4, click **Continue** when the radio is in Firmware Update mode. If the radio is not in this mode, the instruction is displayed again.
- Step 6 is not necessary. The radio starts by itself.

**WARNING:** Do not write the firmware of a UV390 5W to a UV390 10W, or the reverse. Firmware for the wrong radio type is refused.

**CAUTION:** Do not disconnect the programming cable. Do not turn off the radio. If the update fails, do the update again with the same firmware.

### The Voice Codec File

The Sentinel6 firmware has no voice codec of its own. The voice codec comes from a firmware file of the radio manufacturer. That file does not come with the software. The first time that you update or recover a radio, a question is displayed.

**Procedure:**

1. Read the question. It gives the name of the file and the site that the file comes from.
2. Perform one of these steps:
   - Click **Get from the Internet** to get the file from that site.
   - Click **Select File…** to use a file on this computer: the firmware file, or the zip file that holds it.

**Result:**
The update continues. A copy of the file is kept on this computer, and the question is not displayed again.

**NOTE:** A file is used only if it is the correct file. A file with the correct name and other contents is refused.

**NOTE:** Without the voice codec file, the firmware is not written to the radio.

**For a DM32**, the voice codec comes from the Pre-S6 Backup on this computer, and no question is displayed. If this computer has no such backup, click **Select File…** and select the Baofeng firmware file, version 050.

## Installing Sentinel6 Firmware on a New Radio

Writes the Sentinel6 firmware to a radio that has the firmware of its manufacturer (TYT firmware). Sentinel6 CPS shows such a radio as "Radio with TYT firmware". A backup of the radio is made first.

**CAUTION:** The installation replaces the TYT firmware and the TYT codeplug.

**CAUTION:** Select the correct Radio Type. The Radio Type is on the label below the battery and on the box. The wrong Radio Type gives the wrong transmit power. Do not guess.

**Prerequisites:**

- Make sure that only this radio is connected, in normal mode.
- Make sure that the firmware for the Radio Type is in the firmware list.

**Procedure:**

1. Click **Radio**, then **Install Sentinel6 Firmware…**.
2. Select the Radio Type (UV390 5W or UV390 10W).
3. Select the firmware in the firmware list.
4. Enter a Radio Name, for example the name of the user.
5. Enter the Radio ID of the radio. If you leave the field empty, the radio gets Radio ID 1234.
6. Click **Install**.
7. Obey the steps in the window. Do not disconnect the programming cable.

**NOTE:** The Radio ID must be a number from 1 to 16776415. The All Call number is not permitted. You can change the Radio ID later with a Write.

The window shows these steps:

| Step | What occurs |
|---|---|
| Confirm | You read what the install does, then click **Install**. |
| Pre-S6 Backup | The memory of the radio is read 2 times and the 2 copies are compared. The Pre-S6 Backup is saved. The radio starts again. |
| Firmware Update mode | You put the radio in Firmware Update mode. |
| Update | The Sentinel6 firmware is written to the radio. |
| Normal mode | You set the radio to off, then on. |
| Radio Profile | The radio gets its Radio Profile. The factory data of the radio is added to the backup. |
| Radio ID | The radio gets an empty codeplug with its Radio ID. |

The installation takes about 5 minutes. If the 2 copies are not identical, the installation stops and no data is written to the radio.

The window waits for you at the steps "Firmware Update mode" and "Normal mode". There is no time limit. To stop, click **Cancel**.

**NOTE:** After an install, the radio can start in Firmware Update mode the first time. Then "The radio is in Firmware Update mode. Turn off the radio, then turn it on again." is displayed. Turn the radio off and on again.

If the installation stops after the firmware was written, the radio has the Sentinel6 firmware, but it has no Radio Profile. To complete the installation:

1. Connect the radio in normal mode, to the same USB port.
2. Click **Radio**, then **Install Sentinel6 Firmware…**.
3. Click **Complete**.

The firmware is not sent again. The radio is verified, and its factory data goes into its Pre-S6 Backup.

**Result:**
"Installation successful and verified." is displayed. The radio has its Radio ID and an empty codeplug.

After the installation, perform these steps:

1. Open a codeplug.
2. Click **Write**.
3. If the radio uses encryption, click **Write Keys**.

If the step "Radio ID" fails, the Sentinel6 firmware is installed, but the radio has no codeplug yet. Open a codeplug, enter the Radio ID, and click **Write**.

The codeplug of the TYT firmware is not used. Its channels are not copied.

### Installing on a DM32

Sentinel6 CPS shows a DM32 with the firmware of its manufacturer as "Radio with Baofeng firmware". The procedure is the same, with these differences:

- The Radio Type is not asked. The radio reports it.
- When "Turn off the radio. Then turn it on again." is displayed, do this. The backup starts when the radio turns on. This takes about 10 minutes.
- Click **Continue** when the radio is in Firmware Update mode.
- After the update, the radio starts by itself.
- The installation takes about 15 minutes.

The radio must have the Baofeng firmware version 050. With a different version, the installation stops after the backup, and no data is written to the radio.

If the transfer of the firmware stops, do these steps:

1. Click **Radio**, then **Install Sentinel6 Firmware…**.
2. Click **Complete**.
3. Put the radio in Firmware Update mode, then click **Continue**. The firmware is sent again.

### The Pre-S6 Backup

The CPS makes a Pre-S6 Backup before it installs Sentinel6 for the first time. It is in the folder `pre-s6-backups` in the data folder of Sentinel6 CPS. It is a full copy of the memory of the radio, with the encryption keys of the TYT codeplug.

**CAUTION:** Keep this backup in a safe place. Do not delete it.

The Pre-S6 Backup is necessary to put the TYT firmware back on the radio. See "Restoring the OEM Firmware".

**For a DM32**, the Pre-S6 Backup also holds the Baofeng firmware.

## Restoring the OEM Firmware

**Restore to OEM Firmware…** puts the TYT firmware back on a radio with the Sentinel6 firmware. There are 2 ways:

- **Pre-S6 Backup**: the TYT firmware, then the Pre-S6 Backup of the radio. The radio is then as it was before Sentinel6 was installed: its own channels, contacts, keys and settings.
- **Factory Defaults**: the TYT firmware, the TYT fonts and an empty memory. Use this way when the radio has no Pre-S6 Backup. See "Factory Defaults" below.

**CAUTION:** The Sentinel6 firmware, the Sentinel6 codeplug and all Sentinel6 encryption keys are erased from the radio.

**Before you start:**

- Make sure that only this radio is connected, in normal mode.
- For the Pre-S6 Backup way: make sure that the radio has a Pre-S6 Backup on this computer.
- Get the TYT firmware file for the Radio Type of the radio. Sentinel6 CPS does not include TYT firmware. These files are known:

| File | Radio Type |
|---|---|
| MD-UV390-AES(GPS-REC)-S119.38.bin | UV390 5W |
| MD-UV390-AES255(GPS-REC)-S219.74.bin | UV390 5W |
| MD-UV390-10W-AES256(GPS-REC)-S219.43.bin | UV390 10W |
| MD-UV390-10W-AES255(GPS-REC)-S219.74.bin | UV390 10W |

**Procedure:**

1. Click **Radio**, then **Restore to OEM Firmware…**.
2. Select **Pre-S6 Backup**, then click **Select**.
3. If the radio has more than one Pre-S6 Backup, select one.
4. Select the TYT firmware file.
5. Click **Restore**.
6. Obey the steps in the window. Do not disconnect the programming cable.

The window shows these steps:

| Step | What occurs |
|---|---|
| Confirm | You read what the restore does, then click the button to start. |
| Backup | A backup of the radio is taken, as with every firmware update. |
| Check | The Pre-S6 Backup is checked. Its factory data must be identical to the factory data of the radio. |
| Firmware Update mode | You put the radio in Firmware Update mode. |
| Send TYT Firmware | The radio must be the radio of the Pre-S6 Backup. Then the TYT firmware is written to the radio. |
| Normal mode | You set the radio to off, then on. The screen can show black blocks. This is normal. |
| Write Pre-S6 Backup | The radio must be the radio of the Pre-S6 Backup. The memory of the radio is read 2 times. The parts that are not as in the backup are written. |
| Verify | The whole memory of the radio is read again and compared with the backup. |

The restore takes about 15 minutes. If a check fails, no data is written to the radio.

**Result:**
"Done. Radio <name> has TYT firmware <version> and its Pre-S6 Backup from <date>." is displayed. Program the radio with the TYT software from now on.

If the restore stops after the TYT firmware was written, turn on the radio in normal mode. Then click **Restore to OEM Firmware…** again. Only the Pre-S6 Backup is written.

### Factory Defaults

Factory Defaults puts the TYT firmware and the TYT fonts on the radio, from the TYT firmware file. Then it erases the memory of the radio. The TYT fonts are the characters that the radio shows on its screen.

**CAUTION:** The Sentinel6 firmware, the codeplug, the settings and all encryption keys are erased from the radio. The radio cannot give them back.

**Procedure:**

1. Click **Radio**, then **Restore to OEM Firmware…**.
2. Select **Factory Defaults**, then click **Select**.
3. Select the TYT firmware file.
4. Click **Erase and Restore**.
5. Obey the steps in the window. Do not disconnect the programming cable.

| Step | What occurs |
|---|---|
| Confirm | You read what the restore does, then click the button to start. |
| Backup | A backup of the radio is taken, as with every firmware update. |
| Check | The TYT firmware file must be for the Radio Type of the radio. |
| Firmware Update mode | You put the radio in Firmware Update mode. |
| Send TYT Firmware | The TYT fonts and the TYT firmware are written to the radio. |
| Normal mode | You set the radio to off, then on. |
| Erase Memory | The radio must be the radio that got the TYT firmware. Then its codeplug, its settings and its keys are erased. |
| Verify | The memory of the radio is read again. It must be empty, except for the TYT fonts. |

**Result:**
"Done. Radio <name> has TYT firmware <version> and an empty memory." is displayed. Program the radio with TYT's own CPS before you use it. Sentinel6 CPS cannot write a TYT codeplug.

If Factory Defaults stops after the TYT firmware was written, turn on the radio in normal mode. Then click **Restore to OEM Firmware…** again. Only the erase is done again.

### Restoring a DM32

**Restore to OEM Firmware…** puts the Baofeng firmware back on a DM32. The procedure is the same, with these differences:

- **Pre-S6 Backup**: no firmware file is necessary. The Baofeng firmware comes from the Pre-S6 Backup. The newest Pre-S6 Backup of the radio is used.
- **Baofeng Firmware File** is displayed in place of **Factory Defaults**. Use this way when the radio has no Pre-S6 Backup. The Baofeng codeplug from before the install is still in the radio. Sentinel6 CPS accepts one firmware file only: Baofeng firmware 050 for the DM-32UV, with the same content as the firmware that Sentinel6 CPS knows. A different file is not accepted, also if it comes from Baofeng. Keep the Pre-S6 Backup: it is the sure way back.
- Click **Continue** when the radio is in Firmware Update mode.
- After the Baofeng firmware is written, the radio starts by itself.
- In the step "Write Pre-S6 Backup" or "Erase Sentinel6 Data", turn off the radio. Then turn it on again. The step starts when the radio is on.
- After the result is displayed, turn the radio off and on again.

If the restore stops after the transfer started, click **Restore to OEM Firmware…** again. The steps that are not complete are done again.

## Recovering a Radio

Writes firmware to a radio that does not start in normal mode.

**Prerequisites:**

- Make sure that the radio has a Radio Profile from an earlier connection.
- Make sure that only this radio is connected.

**Procedure:**

1. Put the radio in Firmware Update mode:
   1. Turn off the radio.
   2. Press and hold the PTT button and the top side button.
   3. Turn on the radio. The LED blinks green and red.
   4. Release the buttons.
2. Select **Radio → Recover…**
   The firmware list is displayed, with the firmware for all radio types.
3. Select the firmware for the Radio Type of the radio, then click **Select**.
4. Select the Radio Profile of the connected radio.
5. Read step 1, **Confirm**, in the Recover window, and examine the label on the radio.
6. Click **Recover**.
7. Start the radio in normal mode when the instruction is displayed.

**Result:**
"Recover successful and verified" is displayed.

**WARNING:** If the radio has a Pre-S6 Backup, the radio is compared with it before the firmware is written. Without a Pre-S6 Backup, a radio in Firmware Update mode cannot be identified. Make sure that the connected radio is the radio of the selected Radio Profile. Firmware of the wrong radio type can make the radio unserviceable.

**NOTE:** A backup cannot be taken in Firmware Update mode. A Recover does not change the codeplug.

**For a DM32**, connect the programming cable with the radio off. Start with step 2. Put the radio in Firmware Update mode when the instruction is displayed, then click **Continue**. The radio starts by itself after the update.

## Fleet

The **Fleet** view has one row for each radio that has a Radio Profile.

| Column | Meaning |
|---|---|
| **Name** | The name of the radio in its Radio Profile. |
| **Radio Type** | The model and the power of the radio, for example UV390 5W. |
| **Radio ID** | The Radio ID at the last connection. A new Radio ID that is not in the radio yet shows "(not written)". |
| **Hardware ID** | The identifier of the radio. |
| **Codeplug** | The name and the revision of the saved codeplug that the last Write from this computer sent to the radio. |
| **Last Write** | The date of the last Write to the radio from this computer. |
| **Keys** | "Current", "Not current" or "Not written". |
| **Firmware Version** | The firmware version at the last connection. |
| **Firmware Read** | The date of that connection. |

To sort the rows, click a column heading. Click it again for the opposite sequence.

The **Codeplug** column is updated at each **Read** and each **Write** of the radio. "Not a saved revision" means that the codeplug of the radio is not the same as a revision of a saved codeplug.

**NOTE:** The **Fleet** view displays what was known at the last connection of each radio. To get the current data of a radio, connect it.

## Night Colors

Night Colors sets the window to red on black, as the night display of the radio.

To set or remove the night colors, select **View → Night Colors**.

## Files on This Computer

All data is in the folder **Sentinel6CPS** in your home folder.

| Item | Contents |
|---|---|
| The folder **backups** | The backups of each radio. |
| The folder **pre-s6-backups** | The Pre-S6 Backup of each radio. |
| The folder **templates** | One file for each saved codeplug, and the revisions before the current one. |
| The folder **firmware** | The firmware that you got with Check for New Firmware or imported from a file. |
| The folder **codec** | The voice codec file of the radio manufacturer. |
| The folder **wmm** | A newer magnetic model, if you got one. |
| The folder **logs** | A record of each Recover, and the time of each step for a DM32. |
| The Radio Profile file | The Radio Profiles of all radios. |
| The settings file | Your selection for **Set Clock at Write**. |
| The file **firmware-sources.txt** | The web address for new firmware and new versions of Sentinel6 CPS. You can change it. |
| The file **write-check.log** | A record of each part of a Write or a Restore that failed its check: the addresses, and how many bits were different. It contains no data of the radio. |
| Files with the type **.s6keys** | The exported Encryption Keys, where you saved them. |

**CAUTION:** The backups, the Pre-S6 Backups and the exported keys contain key data. Make a copy of the folder on a safe drive. Do not put the folder in a public place.

## Updating Sentinel6 CPS

Installs a newer version of Sentinel6 CPS from Sentinel6 Systems. Sentinel6 CPS looks for it only when you select this command.

**Procedure:**

1. Select **Help → Update Sentinel6 CPS**.
   If there is a newer version, its number is displayed.
2. Click **Update**.
   If the codeplug or the keys have changes that are not saved, a question is displayed. Click **Cancel** to save them first.
3. Wait until the new version starts.
   To stop, click **Cancel** while the file comes in.

The new version takes the place and the file name of the old one, so your shortcuts still work. The version number is in **Help → About Sentinel6 CPS**. The codeplugs, backups and settings do not change. If the new version does not start, you still have the old one.

If this computer has no Internet, get two files from the Sentinel6 Systems page on GitHub on a different computer. One is the Sentinel6 CPS file. The other has the same name with .sig at the end. Put them in one folder on this computer. Then click **Select File…** and select the Sentinel6 CPS file.

**NOTE:** Sentinel6 CPS accepts only a newer version that Sentinel6 Systems signed. The command is not in the menu if you started Sentinel6 CPS from its source files.

## Troubleshooting

### "Not Connected" is displayed

Perform these steps:

- Make sure that the radio is on.
- Make sure that the programming cable is connected to the radio and to the computer.
- Make sure that only one radio is connected.
- Select **Radio → Refresh**, or press F5.
- Use a different USB port of the computer.

### "Radio not recognized" is displayed

The radio does not have Sentinel6 firmware, or the cable is connected to a different device. Sentinel6 CPS works with each Sentinel6 firmware.

### "Update Sentinel6 CPS" is displayed

The firmware on the radio is newer than this version of Sentinel6 CPS and keeps its data in a different way. You can read the radio. To write to it, select **Help → Update Sentinel6 CPS** first.

### "This radio has no Radio Profile" is displayed

Select **Radio → Save Radio Profile…** See "Saving a Radio Profile".

### A command is dimmed

Put the pointer on the command. The hover text tells why the command is off and what to do.

### A caution about the wrong firmware is displayed

The Firmware Type of the radio does not match the radio type in its Radio Profile.

Perform these steps:

1. Do not transmit.
2. Examine the label on the radio.
3. Update the radio with the update package for its radio type.

### "Verification failed" is displayed

The data that was read back from the radio is not identical to the data that was written.

Perform these steps:

1. Make sure that the programming cable is connected correctly.
2. Perform the Write, the Restore or the firmware update again.
3. If the verification fails again, restore the radio from its newest backup.

### A Write or a Restore stops before it is completed

The message tells you if data was written to the radio.

- If "No data was written to the radio." is displayed, the radio is not changed. Perform the Write or the Restore again.
- If the radio has only a part of the data, perform the Write again. If the Write stops again, restore the radio from its newest backup.

During a Write or a Restore, the radio starts again. For some seconds the radio is not connected. This is normal.

### A firmware update stops before it is completed

Perform the firmware update again with the same update package. If the radio does not start in normal mode, see "Recovering a Radio".

### The file of keys does not open

"The passphrase is not correct, or the file is damaged." is displayed. Enter the passphrase again. Make sure that Caps Lock is off.

## Menus and Keys

### File

| Command | Key | Function |
|---|---|---|
| **New Codeplug** | Ctrl+N | Opens the default codeplug: 4 zones with GMRS/FRS, MURS, HAM and NOAA channels. No radio is necessary. |
| **Open Codeplug…** | Ctrl+O | Opens a saved codeplug and displays it. |
| **Import TYT Codeplug…** | | Makes a new codeplug from a file of the TYT CPS. |
| **Save Codeplug** | Ctrl+S | Saves the displayed codeplug as the next revision of the open file. |
| **Save Codeplug As…** | Ctrl+Shift+S | Saves the displayed codeplug as a new file with a name. |
| **Discard Changes** | | Removes the changes that are not saved. |
| **Exit** | Ctrl+Q | Closes Sentinel6 CPS. |

### Radio

| Command | Key | Function |
|---|---|---|
| **Read** | | Reads the codeplug from the radio and displays it. |
| **Write** | | Writes the displayed codeplug to the radio. |
| **Backup** | | Reads the radio 2 times and saves a backup. |
| **Restore From S6 Backup…** | | Writes a Sentinel6 backup to the radio that it came from. |
| **Set Clock at Write** | | Sets the radio's clock from this computer's clock at each Write and Restore. |
| **Update Firmware…** | | Writes firmware from the firmware list to the radio. |
| **Recover…** | | Writes firmware to a radio that does not start in normal mode. |
| **Install Sentinel6 Firmware…** | | Makes a backup of a radio with the firmware of its manufacturer, then writes the Sentinel6 firmware to it. |
| **Restore to OEM Firmware…** | | Puts the OEM firmware back on a Sentinel6 radio, from its Pre-S6 Backup or with Factory Defaults. |
| **Save Radio Profile…** | | Saves the name and the radio type of the radio. |
| **Refresh** | F5 | Examines the connection to the radio again. |
| **Debug → USB PTT and Battery…** | | Shows the USB PTT setting of the radio and its battery report. |

### Codeplug

| Command | Function |
|---|---|
| **Add** | Adds an entry to the displayed list. |
| **Duplicate** | Makes a copy of each selected channel, at the next free number (Ctrl+D). |
| **Edit…** | Opens the selected entry. In the **Fleet** view: changes the name of the selected radio. |
| **Delete** | Removes the selected entry from the codeplug. In the **Fleet** view: deletes the Radio Profile of the selected radio. |
| **Import Channels…** | Adds channels from a channel list file. |

### View

| Command | Function |
|---|---|
| **Radio**, **Display**, **Sound**, **Transmit and Receive**, **Scan**, **Time and Location**, **Power and Battery**, **Buttons and Keypad**, **Channels**, **Zones**, **Contacts**, **RX Group Lists**, **Encryption Keys**, **Fleet** | Displays the view. |
| **Night Colors** | Sets or removes the night colors. |

### Help

| Command | Key | Function |
|---|---|---|
| **User Guide** | F1 | Opens this guide. |
| **Set Up This Computer…** | | Linux: gives your user account access to the radio. Windows: loads the Windows driver to connect to the radio in Firmware Update mode. |
| **Check for a Newer Magnetic Model** | | Looks on the Internet for a newer World Magnetic Model. |
| **Update Sentinel6 CPS** | | Looks on the Internet for a newer version of Sentinel6 CPS. |
| **About Sentinel6 CPS** | | Displays the version. |
