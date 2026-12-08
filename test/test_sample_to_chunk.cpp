/**
 * @file test_sample_to_chunk.cpp
 * @brief Sample-to-chunk lookup across chunk runs.
 */

#include <catch.hpp>
#include <ISOMovies.h>
extern "C"
{
#include <MP4Atoms.h>
}

TEST_CASE("stsc lookupSample resolves the first sample of the next chunk run", "[stsc]")
{
  MP4SampleToChunkAtomPtr stsc = NULL;
  REQUIRE(MP4CreateSampleToChunkAtom(&stsc) == MP4NoErr);

  /* chunks 1-2 hold 2 samples each (samples 1-4), chunks 3+ hold 3 samples each */
  REQUIRE(stsc->setEntry(stsc, 1, 2, 1) == MP4NoErr);
  REQUIRE(stsc->setEntry(stsc, 3, 3, 2) == MP4NoErr);

  struct Expect
  {
    u32 sample, chunk, descIdx, firstInChunk;
  };
  const Expect cases[] = {
    {1, 1, 1, 1}, {2, 1, 1, 1}, {3, 2, 1, 3}, {4, 2, 1, 3},
    {5, 3, 2, 5}, {7, 3, 2, 5}, {8, 4, 2, 8},
  };
  for(const Expect &e : cases)
  {
    CAPTURE(e.sample);
    u32 chunk = 0, descIdx = 0, firstInChunk = 0;
    REQUIRE(stsc->lookupSample((MP4AtomPtr)stsc, e.sample, &chunk, &descIdx, &firstInChunk) ==
            MP4NoErr);
    REQUIRE(chunk == e.chunk);
    REQUIRE(descIdx == e.descIdx);
    REQUIRE(firstInChunk == e.firstInChunk);
  }
  stsc->destroy((MP4AtomPtr)stsc);
}
