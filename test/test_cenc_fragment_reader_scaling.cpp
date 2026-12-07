/**
 * @file test_cenc_fragment_reader_scaling.cpp
 * @brief ISOGetSampleEncryption() on a movie merged from many fragments must not slow down with the
 *        number of fragments (the senc boxes of all fragments were searched through linked lists).
 */
#include "test_cenc_helpers.h"
#include <chrono>

using namespace cencit;

namespace
{
void writeFragments(const std::string &path, u32 fragments, u32 perFragment)
{
  const ISOCencKeyInfo k = ivKey(0x31, 8, 0x01);
  Writer w;
  MP4Handle entryH = w.addEntry("cenc", k, 0, 0);
  REQUIRE(ISOSetTrackFragmentDefaults(w.trak, 40, 8, 1, 0) == MP4NoErr);
  REQUIRE(MP4BeginMediaEdits(w.media) == MP4NoErr);
  REQUIRE(MP4AddMediaSamples(w.media, NULL, 0, NULL, NULL, entryH, NULL, NULL) == MP4NoErr);
  REQUIRE(MP4EndMediaEdits(w.media) == MP4NoErr);
  for(u32 f = 0; f < fragments; f++)
  {
    w.startFragment(1);
    for(u32 s = 0; s < perFragment; s++)
    {
      std::vector<ISOCencKeyInfo> keys(1, k);
      std::vector<ISOCencSubsample> subs(1, sub(1, 2, 16));
      addSample(w.media, NULL, 18, infoOf(keys, subs));
    }
  }
  REQUIRE(MP4WriteMovieToFile(w.moov, path.c_str()) == MP4NoErr);
}

/* microseconds per ISOGetSampleEncryption() call, over samples spread over the whole movie */
double microsPerCall(const std::string &path, u32 total)
{
  Reader r(path);
  const u32 calls = 900, stride = total / calls;
  auto t0 = std::chrono::steady_clock::now();
  for(u32 q = 0; q < calls; q++)
  {
    ISOCencSampleInfo got;
    REQUIRE(ISOGetSampleEncryption(r.media, q * stride + 1, &got) == MP4NoErr);
    REQUIRE(got.subsampleCount == 1);
    ISOFreeCencSampleInfo(&got);
  }
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() / calls * 1e6;
}
} // namespace

TEST_CASE("reading SAI costs the same with 40 times more fragments", "[cenc][sai][cenc-sai]")
{
  const std::string a = "test_cenc_frag_scaling_a.mp4", b = "test_cenc_frag_scaling_b.mp4";
  writeFragments(a, 250, 4);
  writeFragments(b, 10000, 4);
  microsPerCall(a, 1000); /* warm up */
  const double few  = microsPerCall(a, 1000);
  const double many = microsPerCall(b, 40000);
  INFO("250 fragments: " << few << " us/call, 10000 fragments: " << many << " us/call");
  /* a search through the fragments' senc lists costs O(F^2) per call: many times more here */
  CHECK(many < 3 * few + 10);
  std::remove(a.c_str());
  std::remove(b.c_str());
}
