#!/bin/bash
rule=(OUTPUT -d 192.168.1.250 -p tcp --dport 443 -j DNAT --to-destination 192.168.1.250:8443)
if sudo iptables -t nat -C "${rule[@]}"; then
	exit 0
else
	status=$?
	(( status == 1 )) || exit "$status"
fi
exec sudo iptables -t nat -A "${rule[@]}"
