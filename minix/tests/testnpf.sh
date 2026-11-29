#!/bin/sh

# Test the NPF packet filter in the LWIP service: through /dev/npf, then
# with npfctl(8).  Needs root.  The test switches the filter off again and
# flushes it when it is done.

PATH=/bin:/usr/bin:/sbin:/usr/sbin
export PATH

echo -n "Test npf "

cd npf || exit 1

out=`./npfdev_test 2>&1` || { echo "npfdev_test failed:"; echo "$out"; exit 1; }
echo "$out" | tail -n 1 | grep -q '^ok' || { echo "npfdev_test:"; echo "$out"; exit 1; }

# npfctl.  npfdev_test leaves the filter off, with no ruleset.
conf=/tmp/testnpf.$$.conf
tbl=/tmp/testnpf.$$.tbl

cleanup() {
	npfctl stop >/dev/null 2>&1
	npfctl flush >/dev/null 2>&1
	rm -f $conf $tbl
}
trap cleanup 0

fail() {
	echo "npfctl: $*"
	exit 1
}

# Ping 127.0.0.1 once: lo0 traffic, filtered on lo0.
canping() {
	ping -n -c 1 -w 2 127.0.0.1 >/dev/null 2>&1
}

# The normalize procedure is there to load an extension built into npfctl;
# its rule matches nothing that the test sends.
cat > $conf <<'EOF'
procedure "norm" {
	normalize: "min-ttl" 64
}

table <blk> type lpm

group default {
	ruleset "dyn"
	block in final from <blk>
	pass in final proto tcp to 127.0.0.1 port 9 apply "norm"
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
canping || fail "ping blocked with an empty table"

# Table entries (IOC_NPF_TABLE).
npfctl table blk add 127.0.0.1 >/dev/null || fail "table add failed"
npfctl table blk test 127.0.0.1 | grep -q 'match' || fail "table test: no match"
canping && fail "ping passed with 127.0.0.1 in the table"
npfctl table blk rem 127.0.0.1 >/dev/null || fail "table rem failed"
npfctl table blk test 127.0.0.1 >/dev/null 2>&1 && fail "table test: match after rem"
canping || fail "ping blocked after table rem"

# A list longer than npfctl's first buffer (512 bytes), which it grows.
i=1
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

npfctl stop >/dev/null || fail "stop failed"
npfctl flush >/dev/null || fail "flush failed"
npfctl show | grep -q 'filtering:.*inactive' || fail "show: not inactive after stop"

echo "ok"
exit 0
