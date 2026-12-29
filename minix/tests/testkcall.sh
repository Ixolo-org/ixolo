#!/bin/sh

# Kernel calls with bad arguments, issued by the kcalltest service, must fail
# with an error and leave the kernel running.  See kcalltest/kcalltest.c.

PATH=/bin:/usr/bin:/sbin:/usr/sbin
export PATH

echo -n "Test kernel call arguments "

cd kcalltest || exit 1
minix-service up `pwd`/kcalltest -label kcalltest -config kcalltest.conf \
  -script /etc/rs.single
r=$?
minix-service down kcalltest 2>/dev/null

if [ $r -ne 0 ]; then
  echo "failure"
  exit 1
fi

echo "ok"
exit 0
