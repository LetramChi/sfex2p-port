#!/bin/bash
# Copyright (C) 2026 LetramChi and contributors. AGPL-3.0, with the terms of NOTICE.md
# After up.sh: the router of one home opens ports when it is asked (miniupnpd, with nftables).  tools/nettest/upnp.sh ra 1|rb 2 NAT-PMP(yes|no) UPnP(yes|no)
# It wants an address of internet, so the world has to be another one, for up.sh too: export WORLD=11.22.33
r=$1; ip=${WORLD:-203.0.113}.1$2
ip netns exec $r iptables -D FORWARD -i wan -j DROP; ip netns exec $r iptables -D INPUT -i wan -p udp -m conntrack ! --ctstate ESTABLISHED,RELATED -j DROP
ip netns exec $r nft -f - <<N
table inet filter {
 chain miniupnpd { }
 chain forward { type filter hook forward priority 0; policy accept; iifname "wan" ct state established,related accept; iifname "wan" jump miniupnpd; iifname "wan" drop; }
 chain prerouting_miniupnpd { }
 chain postrouting_miniupnpd { }
 chain prerouting { type nat hook prerouting priority -100; policy accept; jump prerouting_miniupnpd; }
 chain postrouting { type nat hook postrouting priority 90; policy accept; jump postrouting_miniupnpd; }
}
N
ip -n $r route add 239.0.0.0/8 dev lan 2>/dev/null
cat > /tmp/$r.conf <<C
ext_ifname=wan
ext_ip=$ip
listening_ip=lan
port=5000
enable_natpmp=$3
enable_upnp=$4
secure_mode=yes
system_uptime=yes
uuid=00000000-0000-0000-0000-00000000000$2
upnp_table_name=filter
upnp_nat_table_name=filter
upnp_forward_chain=miniupnpd
upnp_nat_chain=prerouting_miniupnpd
upnp_nat_postrouting_chain=postrouting_miniupnpd
allow 1024-65535 0.0.0.0/0 1024-65535
C
ip netns exec $r miniupnpd -f /tmp/$r.conf -d -P /tmp/$r.pid > /tmp/$r.log 2>&1 &
sleep 1.5
