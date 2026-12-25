// Bounded Model Checking harness (ESBMC / CBMC) for FormalKernels::ToByteAngle.
// Directly verifies src/Protocol/Packetizer.cpp's entity angle wire conversion under --floatbv.

#include <cassert>
#include <cmath>
#include <cstdint>

#include "../../src/FormalKernels.h"

extern "C"
{
	double __VERIFIER_nondet_double();
}

int main()
{
	// 1. Nondeterministic IEEE-754 double (including NaN, +/-Inf, subnormals, +/-1e308):
	const double Angle = __VERIFIER_nondet_double();
	const int8_t Wire = FormalKernels::ToByteAngle(Angle);

	if (!std::isfinite(Angle))
	{
		assert(Wire == 0);
	}

	// 2. Exact boundary checks:
	assert(FormalKernels::ToByteAngle(0.0) == 0);
	assert(FormalKernels::ToByteAngle(360.0) == 0);
	assert(FormalKernels::ToByteAngle(-360.0) == 0);
	assert(FormalKernels::ToByteAngle(180.0) == 127);
	assert(FormalKernels::ToByteAngle(-180.0) == -127);
	assert(FormalKernels::ToByteAngle(NAN) == 0);
	assert(FormalKernels::ToByteAngle(INFINITY) == 0);
	assert(FormalKernels::ToByteAngle(-INFINITY) == 0);

	return 0;
}
