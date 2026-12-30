#!/bin/sh
# Phase 2, step 8: UNIX-domain credentials (PHASE2.md decision 3(d)).
# netbsd-11's struct sockcred starts with sc_pid, SCM_CREDS moves from 0x04
# to 0x10, LOCAL_CREDS from 1 to 4 (1 is now LOCAL_OCREDS) and UNP_WANTCRED
# from 0x1 to 0x20 (UNP_OWANTCRED).  The UDS service fills sc_pid (libsys
# getsockcred() takes it from PM's reply) and still answers LOCAL_OCREDS
# with the old layout as control type 0x04, for binaries built before.
# socket.h takes only the credential parts here; its routing-socket changes
# (NET_RT_*) go with step 9.
# Regenerates p2-08-uds-creds.tsv from the tree before the step:
#   sh docs/netbsd-sync/p2-08-uds-creds.sh <commit before the step>
# (run from the top of the tree; see README.md for the NetBSD clone).

BASE=${1:?usage: $0 <commit before the step>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/p2-08-uds-creds.tsv \
	--note 'sys/sys/socket.h=only struct sockcred (sc_pid), SOCKCREDSIZE and SCM_CREDS 0x10 from netbsd-11; the NET_RT_* and AF_* changes wait for step 9' \
	sys/sys/socket.h sys/sys/un.h sys/sys/unpcb.h
