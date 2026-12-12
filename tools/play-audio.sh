#!/system/bin/sh
# Play a WAV through the speaker on OnePlus 12 Skyward recovery.
# Usage: play-audio.sh [wav] [maxbytes]
# The audio stack (ADSP, audioadsprpcd, pd-mapper, performance HAL,
# card_state permissions) is brought up by waffle.toml at boot.
WAV=${1:-/data/local/tmp/tone48.wav}
MAXB=${2:-576000}
LP=/apex/com.android.vndk.v34/lib64:/vendor/lib64:/vendor/lib64/hw:/odm/lib64:/system/lib64:/mnt/system/system/lib64
exec env LD_LIBRARY_PATH=$LP WAVFILE=$WAV MAXBYTES=$MAXB /system/bin/agmplay
