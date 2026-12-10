# Radar firmware image

The product build embeds the approved Andar ADT6101P project 6 application
image at `radar.bin`. Its configured version is `3.18.3` and its SHA-256 is
`bf4089fc2a7fc51bfa4bf25a43ac50f27aa192af50ff87619fd624dbf36e7bcd`.

Embedding and automatic upgrade are enabled for this product. Any installed
version that differs from this image — including a different Andar project
number — is upgraded. Same-version firmware is left unchanged. If the radar is
already in its bootloader and requesting XMODEM, the embedded image is sent
even when no prior upgrade journal exists.
