<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->
# Code borrowed under GPL / AGPL

DM32-packet is a private fork, so it may borrow from GPL and AGPL projects (pdn-soundmodem, Dire Wolf, QtSoundModem).
Each borrowed function is listed here and marked at the function with `AGPL-derived:` or `GPL-derived:` and its
source, so it can be rewritten if the image is ever distributed under RadioFoundry's MIT terms.

| Function | File | Source | What was taken |
|---|---|---|---|
| `cfft512` | src/pkt/pkt_ofdm_dsp.c | pdn-soundmodem `src/Packet.SoundModem/Modems/OfdmFm/RealFft.cs`/Transform | radix-2 in-place FFT (made fixed point, half size) |
| `ofdm_rfft`, `ofdm_irfft` | src/pkt/pkt_ofdm_dsp.c | pdn-soundmodem `src/Packet.SoundModem/Modems/OfdmFm/RealFft.cs`/ToBins, ToTimeDomain | real transform conventions (hermitian mirror, DC/Nyquist empty) |
| `ofdm_scramble` | src/pkt/pkt_ofdm_dsp.c | pdn-soundmodem `src/Packet.SoundModem/Modems/OfdmFm/OfdmFmBurstCodec.cs`/Scramble | 9-bit scrambler, seed 0x1FF |
| `ofdm_pad_bit` | src/pkt/pkt_ofdm_dsp.c | pdn-soundmodem `src/Packet.SoundModem/Modems/OfdmFm/OfdmFmBurstCodec.cs`/PadBit | pad-bit hash |
| `ofdm_code_init` | src/pkt/pkt_ofdm_dsp.c | pdn-soundmodem `src/Packet.SoundModem/Modems/OfdmFm/OfdmFmBurstCodec.cs`/_codingById, `OfdmFmCoding.cs`/Puncture | coding id table, puncture patterns |
| `ofdm_coded_bits` | src/pkt/pkt_ofdm_dsp.c | pdn-soundmodem `src/Packet.SoundModem/Modems/OfdmFm/OfdmFmCoding.cs`/CodedBits | punctured length |
| `ofdm_coded_bit` | src/pkt/pkt_ofdm_dsp.c | M0LTE.Fec 0.3.0 (pdn-soundmodem's FEC package, AGPL; github.com/M0LTE/M0LTE.Fec at 1b166fe) `src/M0LTE.Fec/TailBitingEncoder.cs`/Encode | tail-biting register order, polynomials (one bit at a time) |
| `ofdm_gp_b` | src/pkt/pkt_ofdm_dsp.c | M0LTE.Fec 0.3.0 (pdn-soundmodem's FEC package, AGPL; github.com/M0LTE/M0LTE.Fec at 1b166fe) `src/M0LTE.Fec/GpInterleaver.cs`/ChooseB | golden-prime stride NextPrime(floor(n/1.62)), double rounding reproduced |
| `ofdm_viterbi` | src/pkt/pkt_ofdm_dsp.c | M0LTE.Fec 0.3.0 (pdn-soundmodem's FEC package, AGPL; github.com/M0LTE/M0LTE.Fec at 1b166fe) `src/M0LTE.Fec/TailBitingViterbiDecoder.cs`/Decode | tail-biting wrap (w = 6K), traceback index mapping; here integer, butterfly, windowed traceback |
| `ofdm_denoise` | src/pkt/pkt_ofdm_dsp.c | pdn-soundmodem `src/Packet.SoundModem/Modems/OfdmFm/OfdmFmBurstCodec.cs`/Denoise | delay-domain Wiener denoiser of the channel estimate |
| `peak_limit`, `error_cap` | src/pkt/pkt_ofdm.c | pdn-soundmodem `src/Packet.SoundModem/Modems/OfdmFm/OfdmFmBurstCodec.cs`/PeakLimitFor, ErrorCap | crest-factor limits, error caps |
| `header_bits`, `header_bit` | src/pkt/pkt_ofdm.c | pdn-soundmodem `src/Packet.SoundModem/Modems/OfdmFm/OfdmFmBurstCodec.cs`/HeaderSymbols, HeaderBitAt, Coprime | header layout, slot stride |
| `reduce_peaks` | src/pkt/pkt_ofdm.c | pdn-soundmodem `src/Packet.SoundModem/Modems/OfdmFm/OfdmFmBurstCodec.cs`/ReducePeaks | clip and band-limit, three passes |
| `bound_errors` | src/pkt/pkt_ofdm.c | pdn-soundmodem `src/Packet.SoundModem/Modems/OfdmFm/OfdmFmBurstCodec.cs`/BoundCarrierErrors | per-carrier error bound |
| `tx_symbol` | src/pkt/pkt_ofdm.c | pdn-soundmodem `src/Packet.SoundModem/Modems/OfdmFm/OfdmFmBurstCodec.cs`/RenderSymbol, AppendSymbol | symbol render, cyclic prefix, drive |
| `tx_render` | src/pkt/pkt_ofdm.c | pdn-soundmodem `src/Packet.SoundModem/Modems/OfdmFm/OfdmFmBurstCodec.cs`/Render | burst structure, sync/reference/header/payload carriers |
| `sc_hit`, `rx_search` | src/pkt/pkt_ofdm.c | pdn-soundmodem `src/Packet.SoundModem/Modems/OfdmFm/OfdmFmModem.cs`/Metric, Hunt | Schmidl-Cox running sums, thresholds 0.8 / 0.7 |
| `rx_header` | src/pkt/pkt_ofdm.c | pdn-soundmodem `src/Packet.SoundModem/Modems/OfdmFm/OfdmFmBurstCodec.cs`/ReadHeaderWith, Equalised | header soft bits, scaling, field parse and checks |
| `rx_symbol` (sync, references) | src/pkt/pkt_ofdm.c | pdn-soundmodem `src/Packet.SoundModem/Modems/OfdmFm/OfdmFmBurstCodec.cs`/NoiseVariance, ChannelEstimate | noise from the sync's empty bins, reference estimate |
| `measure_delay` | src/pkt/pkt_ofdm.c | pdn-soundmodem `src/Packet.SoundModem/Modems/OfdmFm/OfdmFmBurstCodec.ClockTracking.cs`/MeasureDelay | decision-directed delay fit, widening passes |
| `refine` | src/pkt/pkt_ofdm.c | pdn-soundmodem `src/Packet.SoundModem/Modems/OfdmFm/OfdmFmBurstCodec.ClockTracking.cs`/RefineChannel | decision-directed channel, +-4 taper |
| `noise_weights` | src/pkt/pkt_ofdm.c | pdn-soundmodem `src/Packet.SoundModem/Modems/OfdmFm/OfdmFmBurstCodec.ClockTracking.cs`/NoiseWeights | median +-8 error weights, spur rule, clamp |
| `rx_read`, `axis_llr` | src/pkt/pkt_ofdm.c | pdn-soundmodem `src/Packet.SoundModem/Modems/OfdmFm/OfdmFmConstellation.cs`/SoftBits, Points; `OfdmFmBurstCodec.cs`/DecodeBody | max-log soft bits, Gray rectangular QAM, frame check |
| `rx_decode` | src/pkt/pkt_ofdm.c | pdn-soundmodem `src/Packet.SoundModem/Modems/OfdmFm/OfdmFmBurstCodec.cs`/DecodeBody | readings tried in turn |
| tables (`ofdm_ref`, pilots, drive, `ofdm_qam_a`, `ofdm_gp_thr`) | tools/gen_ofdm_tables.py, src/pkt/pkt_ofdm_tables.h | pdn-soundmodem `src/Packet.SoundModem/Modems/OfdmFm/OfdmFmBurstCodec.cs`/Layout, `OfdmFmGeometry.cs`/PilotMap, `OfdmFmConstellation.cs`/Points | reference pattern (System.Random(20260808)), pilot positions, drive, constellation scale |

Test tools that drive pdn-soundmodem itself (not linked into the image): `tools/ofdm_pdn.fsx`, `tools/ofdm_interop.sh`.

Used as test data only, not code: pdn-soundmodem's recorded samples (`ref/pdn-soundmodem/samples`, through
`tools/corpus_check.py`).
