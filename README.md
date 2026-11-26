
# WVU IEEE Macro Pad Workshop

Basic 3x3 Switch ESP32-C6 powered macro pad.

Also has basic OLED display and Rotary encoder that is connected to volume by default

Params can be changed in the settings to alter the Bluetooth name and Wifi Network settings

Programming of Switches is done via connecting to the captive network that the macropad creates, the details of this connection can be edited in the code


Works with most operating systems AFAIK

# Preset 3 specific additions
***
This version of the macropad code has 3 presets which can be programmed using the web interface.

The presets can be cycles through by long-pressing the rotary encoder button

Additionally, runs key checking in the background with a queue to improve responsiveness of macropad

