# lumi_touch_pt8020

LumiIsle G01 touch board V2 driver. PT8020BS16 capacitive touch
controller over standard I2C, everything hard-coded for the product:

- SDA=GPIO0, SCL=GPIO1, address 0x70, 100 kHz
- Center (TCH0): power toggle
- North (TCH1): brightness + (long press repeats)
- East (TCH2): next effect
- South (TCH3): brightness - (long press repeats)
- West (TCH4): previous effect

Enabled only in the `color_lamp_g01` environment via
`LUMI_TOUCH_PT8020=1`. No user settings. If the touch board is not
connected the driver retries quietly and never blocks startup.
