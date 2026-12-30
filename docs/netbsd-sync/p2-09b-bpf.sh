#!/bin/sh
# Phase 2, step 9b: bpf.h and bpfdesc.h (moved here from step 2; PHASE2.md
# step 9).  BIOC[GS]SEESENT become BIOC[GS]DIRECTION with the same numbers;
# the old values 0 and 1 are BPF_D_IN and BPF_D_INOUT, and BPF_D_OUT (2) is
# new.  struct bpf_d_ext's bde_seesent becomes bde_direction and the struct
# gains bde_locked; lwIP steps through net.bpf.peers by the caller's
# element size, so older netstat binaries still read it.
# Regenerates p2-09b-bpf.tsv from the tree before the step:
#   sh docs/netbsd-sync/p2-09b-bpf.sh <commit before the step>
# (run from the top of the tree; see README.md for the NetBSD clone).

BASE=${1:?usage: $0 <commit before the step>}

exec python3 releasetools/nbsync.py report --rev "$BASE" \
	--manifest docs/netbsd-sync/p2-09b-bpf.tsv \
	--note 'sys/net/bpf.h=netbsd-11 (its bpf_dump/bpf_image prototypes replace the MINIX addition)' \
	sys/net/bpf.h sys/net/bpfdesc.h
