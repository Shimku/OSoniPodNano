#!/bin/sh
# SPDX-License-Identifier: MIT
# Sxmo on the iPod nano 7G (OSoniPodNano's linux.bin): a 240 x 432 touch
# screen and five buttons (Home, Power, Play/Pause, Volume Up and Down,
# kernel/arch/arm/mach-nano7/buttons.c); no modem, no LEDs, no sensors.
# Holding Home 2 s restarts the iPod (the kernel's, before Sxmo sees it).
export SXMO_TOUCHSCREEN_ID="iPod nano touch screen"
export SXMO_POWER_BUTTON="0:0:iPod nano buttons"
export SXMO_VOLUME_BUTTON="0:0:iPod nano buttons"
export SXMO_DMENU_PORTRAIT_LINES="14"
export SXMO_DMENU_LANDSCAPE_LINES="6"
export SXMO_BEMENU_PORTRAIT_LINES="14"
export SXMO_BEMENU_LANDSCAPE_LINES="6"
