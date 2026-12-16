# postmarketOS on the iPod nano: the console's first screen
if [ "$(tty)" = /dev/tty1 ] && [ ! -e /tmp/.hello ]; then
	: > /tmp/.hello
	fastfetch --logo-type small 2>/dev/null || cat /etc/motd
	echo "Hold Home 2 s to go back to the iPod."
fi
