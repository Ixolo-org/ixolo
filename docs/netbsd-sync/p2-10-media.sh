#!/bin/sh
# Phase 2, step 10: interface media (PHASE2.md decision 3(c)).  netbsd-11
# moves SIOC[SG]IFMEDIA from 53/54 to 55/56 and renumbers IFM_2500_T (27 ->
# 29, with new 1000_KX/2500_KX/5000_T/OTHER and the extended subtypes).
# libc keeps translating SIOCGIFMEDIA into MINIX_SIOCGIFMEDIA, which keeps
# 54 because the libc in older binaries sends it; lwIP answers SIOCSIFMEDIA
# on 55 and still on 53.
# Regenerates p2-10-media.tsv from the tree before the step:
#   sh docs/netbsd-sync/p2-10-media.sh <commit before the step>
# (run from the top of the tree; see README.md for the NetBSD clone).

BASE=${1:?usage: $0 <commit before the step>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/p2-10-media.tsv \
	--note 'sys/net/if_media.h=netbsd-11 (MINIX had added IFM_2500_T as 27; netbsd-11 has it as 29)' \
	--note 'sys/sys/sockio.h=netbsd-11, now including SIOC[SG]IFMEDIA 55/56' \
	sys/net/if_media.h sys/sys/sockio.h
