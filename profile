#!/bin/ksh
# Play the campaign under SGI's SpeedShop, to see what takes the time:
#   ./profile +set r_mode 6
# Load a saved game, play half a minute or so, and quit from the menu.  The
# results are in diag/speedshop, one file for each thread.
cd `dirname $0` || exit 1
if [ ! -x /usr/bin/ssrun ]; then
	echo "SpeedShop isn't installed (it's on the ProDev WorkShop CD)."
	exit 1
fi
umask 022
_SPEEDSHOP_OUTPUT_DIRECTORY=`pwd`/diag/speedshop
rm -rf $_SPEEDSHOP_OUTPUT_DIRECTORY
mkdir -p $_SPEEDSHOP_OUTPUT_DIRECTORY || exit 1
RUN="/usr/bin/ssrun -${EXPERIMENT:-usertime}"
export _SPEEDSHOP_OUTPUT_DIRECTORY RUN
./play campaign +set sp_speeds 1 "$@"
chmod -R a+rX $_SPEEDSHOP_OUTPUT_DIRECTORY
ls $_SPEEDSHOP_OUTPUT_DIRECTORY
