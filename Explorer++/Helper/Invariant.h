// Copyright (C) Explorer++ Project
// SPDX-License-Identifier: GPL-3.0-only
// See LICENSE in the top level directory

#pragma once

#include <intrin.h>
#include <cstdlib>

namespace Invariant
{

[[noreturn]] inline void Fail()
{
	__debugbreak();
	std::abort();
}

}

#define CHECK(condition) (static_cast<bool>(condition) ? static_cast<void>(0) : ::Invariant::Fail())
#define CHECK_EQ(left, right) CHECK((left) == (right))
#define CHECK_NE(left, right) CHECK((left) != (right))
#define CHECK_GE(left, right) CHECK((left) >= (right))
#define CHECK_GT(left, right) CHECK((left) > (right))
#define CHECK_LT(left, right) CHECK((left) < (right))

#ifdef NDEBUG
	#define DCHECK(condition) static_cast<void>(sizeof(static_cast<bool>(condition)))
#else
	#define DCHECK(condition) CHECK(condition)
#endif

#define DCHECK_EQ(left, right) DCHECK((left) == (right))
#define DCHECK_NE(left, right) DCHECK((left) != (right))
#define DCHECK_GE(left, right) DCHECK((left) >= (right))
