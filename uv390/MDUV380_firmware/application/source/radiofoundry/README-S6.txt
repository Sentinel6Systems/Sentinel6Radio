RadioFoundry ambeFec (MIT, see LICENSE and AUTHORS in this folder), for Sentinel6 SPDR: the error protection and
interleave of the 49 voice places (SPDR protocol 4.1).
ambeFec.c and ambeFec.h are unchanged copies of RadioFoundry core/dmr/ambe/ambeFec.c and ambeFec.h
as held in the DM32 host-test tree (the protocol names commit 2eab66fd):
  ambeFec.c  sha256 2484f243377f3fc63e1f9ad90f92e4aa24e5ef2f67a3fd51747dae1f70098079
  ambeFec.h  sha256 21b3a8cab5377e0bdea5f4598bb1a9c204134ee969d6b7497fa61e445bf49947
LICENSE and AUTHORS are RadioFoundry's own files, copied unchanged. Compiled only with ENABLE_SPDR=1 (Makefile).
