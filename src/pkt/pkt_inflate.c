// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// tinf's inflate (tinflate_c.h: its tinflate.c, zlib licence, unchanged; docs/BORROWED.md), built here so it isn't a
// .c the firmware's wildcard compiles with the image's warnings as they are: with a 32-bit int it compares a pointer
// difference with an unsigned length (-Wsign-compare, after a check that the difference isn't negative), which the
// image build counts as a warning. Its decoder state (two Huffman trees, about 1.2 KB) is on the stack of whoever calls
// tinf_uncompress: 1.6 KB in all on the C-SKY (-fstack-usage).
#pragma GCC diagnostic ignored "-Wsign-compare"
#include "tinflate_c.h"
