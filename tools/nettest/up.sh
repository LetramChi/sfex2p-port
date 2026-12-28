#!/bin/bash
# Copyright (C) 2026 LetramChi and contributors. AGPL-3.0, with the terms of NOTICE.md
# Two homes with their routers, and an internet between them, in one Linux PC (root):  tools/nettest/up.sh cone|strict cone|strict
# strict: the router uses another port for each address, and nobody can call in. The world is 203.0.113.0/24, the PCs are the namespaces pa and pb.
# The code server is KOF XI United's (server/kofxi-match):  npx wrangler dev --ip 0.0.0.0   or tools/nettest/codes.py
# Then, in each one:
#   export SFEX_MATCH_SERVER=http://203.0.113.1:8787 SFEX_STUN=203.0.113.1:3478,203.0.113.2:3478
#   ip netns exec pa ./Street_Fighter_EX2_Plus --no-launcher --net-room host        (it says the code)
#   ip netns exec pb ./Street_Fighter_EX2_Plus --no-launcher --net-room CODE        (in another folder)
for n in ra rb pa pb; do ip netns del $n 2>/dev/null; done; ip link del wa 2>/dev/null; ip link del wb 2>/dev/null; ip link del br9 2>/dev/null; pkill -f '^python3 .*stun.py'
ip link add br9 type bridge; ip addr add 203.0.113.1/24 dev br9; ip addr add 203.0.113.2/24 dev br9; ip link set br9 up
i=0
for x in a b; do i=$((i+1)); k=$1; shift
 ip netns add r$x; ip netns add p$x
 ip link add w$x type veth peer name wan netns r$x; ip link set w$x master br9 up
 ip -n r$x link add lan type veth peer name eth netns p$x
 ip -n r$x addr add 203.0.113.1$i/24 dev wan; ip -n r$x addr add 192.168.1.1/24 dev lan
 ip -n p$x addr add 192.168.1.10/24 brd + dev eth        # both homes have the same numbers, as is usual
 for d in lo wan lan; do ip -n r$x link set $d up; done; ip -n p$x link set lo up; ip -n p$x link set eth up
 ip -n p$x route add default via 192.168.1.1
 ip netns exec r$x sysctl -qw net.ipv4.ip_forward=1
 R=""; [ $k = strict ] && R="--random-fully"
 ip netns exec r$x iptables -t nat -A POSTROUTING -o wan -j MASQUERADE $R
 ip netns exec r$x iptables -A FORWARD -i wan -m conntrack --ctstate ESTABLISHED,RELATED -j ACCEPT
 ip netns exec r$x iptables -A FORWARD -i wan -j DROP
 ip netns exec r$x iptables -A INPUT -i wan -p udp -m conntrack ! --ctstate ESTABLISHED,RELATED -j DROP
 done
python3 $(dirname $0)/stun.py 203.0.113.1 & python3 $(dirname $0)/stun.py 203.0.113.2 &
sleep 0.5
