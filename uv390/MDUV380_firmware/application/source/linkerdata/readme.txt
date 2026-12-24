The codec binary section the linker needs is an empty placeholder: 297904 bytes, all 0xFF.

The Makefile writes it to this folder as codec_bin_section_1.bin (head -c 297904 /dev/zero | tr '\000' '\377').
