#!/bin/sh
# Copyright The Phorepoc Authors
# SPDX-License-Identifier: EPL-2.0
# tests/hyp/run.sh -- build and run the hypervisor's host test (any g++ or clang++, CXX= picks one).
set -eu
H=$(cd "$(dirname "$0")" && pwd); T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
${CXX:-g++} -std=c++11 -O1 -g -Wall -Wextra -fsanitize=address,undefined -I "$H/../../os/kernel/arm64/hyp" "$H/hyp_test.cpp" -o "$T/t"
"$T/t"
