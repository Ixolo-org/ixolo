#!/bin/sh

# DS and devman requests that must be refused, or must leave the stored
# state intact, issued by the dstest service.  See dstest/dstest.c.

PATH=/bin:/usr/bin:/sbin:/usr/sbin
export PATH

echo -n "Test DS and devman requests "

cd dstest || exit 1
minix-service up `pwd`/dstest -label dstest -config dstest.conf \
  -script /etc/rs.single
r=$?
minix-service down dstest 2>/dev/null

if [ $r -ne 0 ]; then
  echo "failure"
  dmesg 2>/dev/null | tail -15; tail -15 /var/log/messages 2>/dev/null
  exit 1
fi

echo "ok"
exit 0
