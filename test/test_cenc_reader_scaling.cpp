/**
 * @file test_cenc_reader_scaling.cpp
 * @brief ISOGetSampleEncryption() must not get slower with the sample number (the saio entry of a
 *        library-written flat file is a single offset: locating the SAI of sample n must be O(1)).
 */
#include "test_cenc_helpers.h"
#include <chrono>

using namespace cencit;

namespace
{
double secondsFor(MP4Media media, u32 first, u32 count)
{
  auto t0 = std::chrono::steady_clock::now();
  for(u32 i = 0; i < count; i++)
  {
    ISOCencSampleInfo got;
    REQUIRE(ISOGetSampleEncryption(media, first + i, &got) == MP4NoErr);
    REQUIRE(got.subsampleCount == (first + i - 1) % 3);
    ISOFreeCencSampleInfo(&got);
  }
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}
} // namespace

TEST_CASE("reading SAI of late samples costs the same as of early samples", "[cenc][sai][cenc-sai]")
{
  const std::string path = "test_cenc_reader_scaling.mp4";
  const u32 N            = 300000;
  const ISOCencKeyInfo k = ivKey(0x31, 8, 0x01);
  {
    Writer w;
    MP4Handle entryH = w.addEntry("cenc", k, 0, 0);
    REQUIRE(MP4BeginMediaEdits(w.media) == MP4NoErr);
    for(u32 i = 0; i < N; i++)
    {
      std::vector<ISOCencKeyInfo> keys(1, k);
      std::vector<ISOCencSubsample> subs;
      for(u32 j = 0; j < i % 3; j++) /* 0, 1 or 2 subsamples: sizes differ, so saiz has a table */
        subs.push_back(sub(1, 2, 16));
      addSample(w.media, i == 0 ? entryH : NULL, 8 + 32 * (i % 3), infoOf(keys, subs));
    }
    REQUIRE(MP4EndMediaEdits(w.media) == MP4NoErr);
    REQUIRE(MP4WriteMovieToFile(w.moov, path.c_str()) == MP4NoErr);
  }
  Reader r(path);
  const u32 span = 3000;
  secondsFor(r.media, 1, 10); /* warm up (builds the cache in a fixed reader) */
  const double early = secondsFor(r.media, 1, span);
  const double late  = secondsFor(r.media, N - span + 1, span);
  INFO("early " << early << " s, late " << late << " s for " << span << " samples each");
  /* O(n) per call makes the late samples ~N/2 times the base cost slower; allow generous noise */
  CHECK(late < 5 * early + 0.02);
  std::remove(path.c_str());
}
