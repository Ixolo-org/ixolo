#!/bin/sh

# Test the NPF packet filter in the LWIP service: through /dev/npf, then
# with npfctl(8), then its NAT.  Needs root.  The test switches the filter
# off again and flushes it when it is done.

PATH=/bin:/usr/bin:/sbin:/usr/sbin
export PATH

echo -n "Test npf "

cd npf || exit 1

out=`./npfdev_test 2>&1` || { echo "npfdev_test failed:"; echo "$out"; exit 1; }
echo "$out" | tail -n 1 | grep -q '^ok' || { echo "npfdev_test:"; echo "$out"; exit 1; }

# npfctl.  npfdev_test leaves the filter off, with no ruleset.
conf=/tmp/testnpf.$$.conf
badconf=/tmp/testnpf.$$.bad.conf
v6conf=/tmp/testnpf.$$.v6.conf
tbl=/tmp/testnpf.$$.tbl
cst=/tmp/testnpf.$$.cst
addr6=fd00:5::1		# a ULA address, added to lo0 for a while

cleanup() {
	npfctl stop >/dev/null 2>&1
	npfctl flush >/dev/null 2>&1
	ifconfig lo0 inet6 $addr6 delete >/dev/null 2>&1
	rm -f $conf $badconf $v6conf $tbl $cst
}
trap cleanup 0
trap 'cleanup; exit 1' HUP INT TERM

fail() {
	echo "npfctl: $*"
	exit 1
}

# Ping 127.0.0.1 or ::1 once: lo0 traffic, filtered on lo0.
canping() {
	ping -n -c 1 -w 2 127.0.0.1 >/dev/null 2>&1
}

canping6() {
	ping6 -n -c 1 -X 2 ::1 >/dev/null 2>&1
}

cat > $cst <<'EOF'
198.51.100.1
198.51.100.2
EOF

# The normalize procedure is there to load an extension built into npfctl;
# its rule matches nothing that the test sends.  So does the ifaddrs(lo0)
# rule, which is there to make NPF keep a table of lo0's addresses.
cat > $conf <<EOF
\$lo = inet4(lo0)

procedure "norm" {
	normalize: "min-ttl" 64
}

table <blk> type lpm
table <cst> type const file "$cst"

group default {
	ruleset "dyn"
	block in final from <blk>
	pass in final proto tcp to \$lo port 9 apply "norm"
	pass in final proto tcp to ifaddrs(lo0) port 9
	pass all
}
EOF

npfctl validate $conf >/dev/null || fail "validate failed"
npfctl show | grep -q 'filtering:.*inactive' || fail "show: not inactive at the start"

npfctl reload $conf >/dev/null || fail "reload failed"
npfctl start >/dev/null || fail "start failed"
out=`npfctl show` || fail "show failed"
echo "$out" | grep -q 'filtering:.*[^n]active' || fail "show: not active after start"
echo "$out" | grep -q 'config:.*loaded' || fail "show: no config after reload"
echo "$out" | grep -q 'table <blk>' || fail "show: no table"
echo "$out" | grep -q 'table <cst>' || fail "show: no const table"
canping || fail "ping blocked with an empty table"

# Const tables (CDB copy + list).
npfctl table cst test 198.51.100.1 | grep -q 'match' || fail "const table test: no match"
npfctl table cst test 198.51.100.3 >/dev/null 2>&1 && fail "const table test: unexpected match"
out=`npfctl table cst list 2>&1` || fail "const table list failed: $out"
n=`echo "$out" | grep -c '^198\.51\.100\.'`
[ "$n" = 2 ] || fail "const table list: $n entries, expected 2:
$out"

# Failed npfctl reload must report the error cleanly and keep the active config.
cat > $badconf <<'EOF'
set no.such.param 1

group default {
	pass all
}
EOF
out=`npfctl reload $badconf 2>&1`
rc=$?
[ "$rc" = 1 ] || fail "bad param reload exited $rc, expected 1: $out"
echo "$out" | grep -q 'invalid parameter' || fail "bad param reload: unexpected error: $out"

out=`npfctl show` || fail "show failed after rejected reload"
echo "$out" | grep -q 'config:.*loaded' || fail "show: config lost after rejected reload"

# The interface address table, which follows lo0's addresses.
ifaddrs() {
	npfctl table .ifnet-lo0 list 2>&1
}
out=`ifaddrs` || fail "ifaddrs(lo0) table list failed: $out"
echo "$out" | grep -qx '127\.0\.0\.1' || fail "ifaddrs(lo0): no 127.0.0.1:
$out"
echo "$out" | grep -qx '::1' || fail "ifaddrs(lo0): no ::1:
$out"
ifconfig lo0 inet6 $addr6 alias || fail "cannot add $addr6 to lo0"
out=`ifaddrs`
echo "$out" | grep -qx "$addr6" || fail "ifaddrs(lo0): no $addr6 once added:
$out"
ifconfig lo0 inet6 $addr6 delete || fail "cannot delete $addr6 from lo0"
out=`ifaddrs`
echo "$out" | grep -q "$addr6" && fail "ifaddrs(lo0): $addr6 once deleted:
$out"

# Table entries (IOC_NPF_TABLE).
npfctl table blk add 127.0.0.1 >/dev/null || fail "table add failed"
npfctl table blk test 127.0.0.1 | grep -q 'match' || fail "table test: no match"
canping && fail "ping passed with 127.0.0.1 in the table"
npfctl table blk rem 127.0.0.1 >/dev/null || fail "table rem failed"
npfctl table blk test 127.0.0.1 >/dev/null 2>&1 && fail "table test: match after rem"
canping || fail "ping blocked after table rem"

# Exact fit in npfctl's first 512-byte buffer (21 * 24 = 504 bytes), then
# growing past it to 40 entries.
i=1
while [ $i -le 21 ]; do
	npfctl table blk add 10.0.0.$i >/dev/null || fail "table add 10.0.0.$i failed"
	i=$((i + 1))
done
out=`npfctl table blk list 2>&1` || fail "table list (21) failed: $out"
n=`echo "$out" | grep -c '^10\.0\.0\.'`
[ "$n" = 21 ] || fail "table list: $n entries, expected 21:
$out"
while [ $i -le 40 ]; do
	npfctl table blk add 10.0.0.$i >/dev/null || fail "table add 10.0.0.$i failed"
	i=$((i + 1))
done
out=`npfctl table blk list 2>&1` || fail "table list failed: $out"
n=`echo "$out" | grep -c '^10\.0\.0\.'`
[ "$n" = 40 ] || fail "table list: $n entries, expected 40:
$out"
npfctl table blk flush >/dev/null || fail "table flush failed"
[ -z "`npfctl table blk list`" ] || fail "table list: entries after flush"

# A whole new table (IOC_NPF_TABLE_REPLACE).
echo 127.0.0.1 > $tbl
npfctl table blk replace $tbl >/dev/null || fail "table replace failed"
canping && fail "ping passed with 127.0.0.1 in the new table"
npfctl table blk flush >/dev/null || fail "table flush failed"
canping || fail "ping blocked after table flush"

# Dynamic rules (IOC_NPF_RULE).
out=`npfctl rule dyn add block in final proto icmp from 127.0.0.1` ||
	fail "rule add failed"
id=`echo "$out" | sed -n 's/^OK //p'`
[ -n "$id" ] || fail "rule add: no rule ID in '$out'"
canping && fail "ping passed with a dynamic rule blocking it"
out=`npfctl rule dyn list 2>&1` || fail "rule list failed: $out"
echo "$out" | grep -q 'icmp.*127\.0\.0\.1' || fail "rule list: no rule:
$out"
npfctl rule dyn rem-id $id >/dev/null || fail "rule rem-id failed"
canping || fail "ping blocked after rule rem-id"

# Statistics (IOC_NPF_STATS).
# The pings above were blocked by rules, so the count is not zero.
npfctl stats | grep -q '[1-9][0-9]* ruleset block' ||
	fail "stats: no blocks by rules counted"

# IPv6 multi-word CIDR comparisons in groups (NetBSD PR bin/55403).
cat > $v6conf <<'EOF'
group default {
	block in final family inet6 from { 2001:db8::2, 2001:db8:1::2 }
	pass all
}
EOF
npfctl reload $v6conf >/dev/null || fail "v6 allow reload failed"
canping6 || fail "ping6 ::1 falsely blocked by IPv6 address list"

cat > $v6conf <<'EOF'
group default {
	block in final family inet6 from { ::1, 2001:db8::2 }
	pass all
}
EOF
npfctl reload $v6conf >/dev/null || fail "v6 block reload failed"
canping6 && fail "ping6 ::1 passed despite being in block list"

# Stateful IPv6 ICMPv6 tracking (npf_state.c IPPROTO_ICMPV6).
cat > $v6conf <<'EOF'
group default {
	pass stateful out final family inet6 proto ipv6-icmp all
	block all
}
EOF
npfctl reload $v6conf >/dev/null || fail "v6 stateful icmpv6 reload failed"
canping6 || fail "ping6 ::1 failed with stateful ipv6-icmp rule"

npfctl stop >/dev/null || fail "stop failed"
npfctl flush >/dev/null || fail "flush failed"
npfctl show | grep -q 'filtering:.*inactive' || fail "show: not inactive after stop"

# NAT, with npfctl.  It too leaves the filter off and flushed.
out=`./npfnat_test 2>&1` || { echo "npfnat_test failed:"; echo "$out"; exit 1; }
echo "$out" | tail -n 1 | grep -q '^ok' || { echo "npfnat_test:"; echo "$out"; exit 1; }

echo "ok"
exit 0
