// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The PACKET/P Authors
// tinf's inflate (tinflate_c.h: its tinflate.c, zlib licence, unchanged; docs/BORROWED.md), built here so it isn't a
// .c the firmware's wildcard compiles with the image's warnings as they are: with a 32-bit int it compares a pointer
// difference with an unsigned length (-Wsign-compare, after a check that the difference isn't negative), which the
// image build counts as a warning. Its decoder state (two Huffman trees, about 1.2 KB) is static here, not on the
// caller's stack (the radio's UI task, stack-check.md: 1.6 KB there overflowed it): one decode at a time, the
// WhatsPac session's on the UI task. Its asserts are off (NDEBUG): one pulls in printf's 1.4 KB of stack.
#define TINF_DATA_STORAGE	static
#ifndef NDEBUG
#define NDEBUG
#endif
#pragma GCC diagnostic ignored "-Wsign-compare"
#include "tinflate_c.h"
