// Oracle: G4KLX MMDVM-TNC's IL2P encoder and decoder (GPL-2.0, ref/MMDVM-TNC), behind a C interface for the tests.
// The Makefile copies its sources next to stub/ headers so its debug and board headers drop out.
#include "IL2PTX.h"
#include "IL2PRX.h"
#include <cstring>

extern "C" unsigned oracle_mmdvm_encode(const unsigned char *in, unsigned n, unsigned char *out)
{
	static CIL2PTX tx;
	return tx.process(in, (uint16_t)n, out);
}

// Returns the AX.25 length, 0 on failure
extern "C" unsigned oracle_mmdvm_decode(const unsigned char *enc, unsigned char *out)
{
	static CIL2PRX rx;
	if (!rx.processHeader(enc, out)) {
		return 0;
	}
	if (!rx.processPayload(enc + 15, out)) {
		return 0;
	}
	unsigned len = rx.getHeaderLength() + rx.getPayloadLength();
	if (!rx.checkCRC(out, enc + 15 + rx.getPayloadLength() + rx.getPayloadParityLength())) {
		return 0;
	}
	return len;
}
