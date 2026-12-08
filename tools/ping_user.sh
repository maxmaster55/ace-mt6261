#!/usr/bin/env bash
# Call the user over to the phone: laptop volume to 80 %, a bell, then the
# message spoken aloud (if speech is available).
#   ping_user.sh "Phone: take the battery out and plug USB in"
msg=${1:-"The phone needs you"}
sounds=/run/current-system/sw/share/sounds/freedesktop/stereo
wpctl set-mute @DEFAULT_AUDIO_SINK@ 0 2>/dev/null
wpctl set-volume @DEFAULT_AUDIO_SINK@ 0.80 2>/dev/null
for _ in 1 2; do pw-play "$sounds/phone-incoming-call.oga" 2>/dev/null; done
command -v spd-say >/dev/null && spd-say -w "$msg" 2>/dev/null
true
