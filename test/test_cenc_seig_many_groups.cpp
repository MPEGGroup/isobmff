/**
 * @file test_cenc_seig_many_groups.cpp
 * @brief Writing a track whose samples all need their own seig group (e.g. a new KID per sample)
 *        must not be quadratic: the group of a sample was found by a linear search over all groups.
 */
#include "test_cenc_helpers.h"
#include <chrono>

using namespace cencit;

TEST_CASE("one seig group per sample is written in linear time", "[cenc][sai][cenc-sai]")
{
  const std::string path   = "test_cenc_seig_many_groups.mp4";
  const u32 N              = 60000;
  const ISOCencKeyInfo def = ivKey(0x01, 8, 0x01);
  double seconds           = 0;
  {
    Writer w;
    MP4Handle entryH = w.addEntry("cenc", def, 0, 0);
    REQUIRE(MP4BeginMediaEdits(w.media) == MP4NoErr);
    for(u32 i = 0; i < N; i++)
    {
      ISOCencKeyInfo k = ivKey(0x02, 8, 0x01);
      k.KID[12]        = (u8)(i >> 24);
      k.KID[13]        = (u8)(i >> 16);
      k.KID[14]        = (u8)(i >> 8);
      k.KID[15]        = (u8)i; /* a KID of its own: a seig group of its own */
      std::vector<ISOCencKeyInfo> keys(1, k);
      std::vector<ISOCencSubsample> subs;
      addSample(w.media, i == 0 ? entryH : NULL, 16, infoOf(keys, subs));
    }
    REQUIRE(MP4EndMediaEdits(w.media) == MP4NoErr);
    auto t0 = std::chrono::steady_clock::now();
    REQUIRE(MP4WriteMovieToFile(w.moov, path.c_str()) == MP4NoErr);
    seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  }
  INFO("writing " << N << " samples with " << N << " seig groups took " << seconds << " s");
  CHECK(seconds < 2.0); /* the linear search needed several seconds even with optimization */

  const Bytes file  = readFile(path);
  const size_t sgpd = findBox(file, "sgpd");
  REQUIRE(sgpd != (size_t)-1);
  CHECK(be32(file, sgpd + 20) == N); /* entry_count */
  Reader r(path);
  for(u32 i = 0; i < N; i += 997)
  {
    ISOCencSampleInfo got;
    REQUIRE(ISOGetSampleEncryption(r.media, i + 1, &got) == MP4NoErr);
    REQUIRE(got.keyCount == 1);
    CHECK(got.keys[0].KID[15] == (u8)i);
    CHECK(got.keys[0].KID[14] == (u8)(i >> 8));
    ISOFreeCencSampleInfo(&got);
  }
  std::remove(path.c_str());
}
