#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The PACKET/P Authors
# Run a command on the build VM (../research/vm/state.env) in a fresh copy of DM32-packet and the RadioFoundry pin.
#   tools/vm.sh 'make -C tests test'
# Copies src/, tests/, tools/, docs/ and the references the tests use; RadioFoundry from git at $PIN.
set -eu
cd "$(dirname "$0")/.."
. tools/pin.sh
D=${VMDIR:-/root/packet}	# another directory lets two runs share the VM
VM=../research/vm
HOST=$(sed -n 's/^HOST=//p' $VM/state.env)
SSH="ssh -i $VM/key -o UserKnownHostsFile=$VM/kh -o BatchMode=yes root@$HOST"
{
	tar c --exclude=.git --exclude=tests/build src patches tests/*.c tests/*.py tests/bpq tests/Makefile tests/csky $(ls -d tests/caps tests/qpsk 2>/dev/null) tools docs ref/pymodem ref/pdn-soundmodem/samples/ninotnc ref/pdn-soundmodem/samples/qtsm ref/pdn-soundmodem/samples/pdn/pdn-mode00-fsk9600-50ms-48k.wav ref/pdn-soundmodem/samples/pdn/pdn-mode02-fsk9600-il2p-50ms-48k.wav ref/pdn-soundmodem/samples/pdn/pdn-mode04-fsk4800-il2p-50ms-48k.wav ref/pdn-soundmodem/samples/pdn/pdn-mode05-qpsk3600-50ms-48k.wav ref/pdn-soundmodem/samples/pdn/pdn-mode07-afsk1200-il2p-50ms-48k.wav ref/pdn-soundmodem/samples/demo emu
} | $SSH "rm -rf $D && mkdir -p $D && tar x -C $D"
if ! $SSH "[ -f /root/rf/.pin ] && [ \"\$(cat /root/rf/.pin)\" = $RF_PIN ]"; then
	git -C "$(rf_repo)" archive "$RF_PIN" | $SSH "rm -rf /root/rf && mkdir /root/rf && tar x -C /root/rf && echo $RF_PIN > /root/rf/.pin"
fi
$SSH "cd $D && RF=/root/rf; export RF; $1"
