/**
 * @file test_cenc_seig_pattern.cpp
 * @brief Samples of sample entries with different tenc patterns do not share a seig group.
 */
#include "test_cenc_helpers.h"
#include <algorithm>

using namespace cencit;

TEST_CASE("samples of entries with different tenc patterns do not share a seig group",
          "[cenc][sai][cenc-sai]")
{
  const std::string path = "test_cenc_seig_pattern.mp4";
  const ISOCencKeyInfo a = ivKey(0xA1, 8, 0x01), b = ivKey(0xB2, 8, 0x01), x = ivKey(0xC3, 8, 0x09);
  {
    Writer w;
    MP4Handle e1 = w.addEntry("cbcs", a, 1, 9);
    MP4Handle e2 = w.addEntry("cbcs", b, 2, 8);
    REQUIRE(MP4BeginMediaEdits(w.media) == MP4NoErr);
    /* sample 1 in entry 1 and sample 2 in entry 2 both use key x, which differs from both tenc */
    for(int i = 0; i < 2; i++)
    {
      std::vector<ISOCencKeyInfo> keys(1, x);
      std::vector<ISOCencSubsample> subs(1, sub(1, 4, 32));
      addSample(w.media, i == 0 ? e1 : e2, 36, infoOf(keys, subs));
    }
    REQUIRE(MP4EndMediaEdits(w.media) == MP4NoErr);
    REQUIRE(MP4WriteMovieToFile(w.moov, path.c_str()) == MP4NoErr);
  }
  const Bytes file  = readFile(path);
  const size_t sgpd = findBox(file, "sgpd");
  REQUIRE(sgpd != (size_t)-1);
  const u32 entries = be32(file, sgpd + 20);
  REQUIRE(entries == 2);
  /* entry payloads (v1, default_length > 0): byte 1 of each is (crypt << 4) | skip */
  const u32 len = be32(file, sgpd + 16);
  std::vector<u8> patterns;
  for(u32 i = 0; i < entries; i++)
    patterns.push_back(file[sgpd + 24 + i * len + 1]);
  std::sort(patterns.begin(), patterns.end());
  CHECK(patterns[0] == 0x19);
  CHECK(patterns[1] == 0x28);
  std::remove(path.c_str());
}
