/**
 * @file test_cenc_saie_fragment.cpp
 * @brief The 'saie' brand must reach ftyp of a fragmented file when only a later fragment needs a
 *        saiz version above 0 (the first ISOStartMovieFragment() has already serialized ftyp).
 */
#include "test_cenc_helpers.h"

using namespace cencit;

TEST_CASE("fragmented file: saie brand when a later fragment has saiz version 1",
          "[cenc][sai][cenc-sai]")
{
  const std::string path = "test_cenc_saie_fragment.mp4";
  const ISOCencKeyInfo k = ivKey(0x44, 8, 0x55);
  std::vector<std::vector<ISOCencSubsample>> subsOf;
  {
    Writer w;
    MP4Handle entryH = w.addEntry("cenc", k, 0, 0);
    REQUIRE(ISOSetTrackFragmentDefaults(w.trak, 40, 8, 1, 0) == MP4NoErr);
    REQUIRE(MP4BeginMediaEdits(w.media) == MP4NoErr);
    REQUIRE(MP4AddMediaSamples(w.media, NULL, 0, NULL, NULL, entryH, NULL, NULL) == MP4NoErr);
    REQUIRE(MP4EndMediaEdits(w.media) == MP4NoErr);
    for(int f = 0; f < 3; f++)
    {
      w.startFragment(1);
      for(int s = 0; s < 2; s++)
      {
        std::vector<ISOCencKeyInfo> keys(1, k);
        std::vector<ISOCencSubsample> subs;
        /* fragment 0 and 2: 16 bytes of SAI; fragment 1: 8 + 2 + 6 * 50 = 310 bytes (> 255) */
        const u32 n = (f == 1) ? 50 : 1;
        for(u32 j = 0; j < n; j++)
          subs.push_back(sub(1, 1 + j, 16));
        subsOf.push_back(subs);
        addSample(w.media, NULL, 64, infoOf(keys, subs));
      }
    }
    REQUIRE(MP4WriteMovieToFile(w.moov, path.c_str()) == MP4NoErr);
  }
  const Bytes file  = readFile(path);
  const size_t ftyp = findBox(file, "ftyp");
  REQUIRE(ftyp == 0);
  const size_t ftypEnd = be32(file, ftyp);
  /* the box after ftyp must be the moov, so that the patched header is consistent */
  REQUIRE(ftypEnd + 8 <= file.size());
  CHECK(std::memcmp(&file[ftypEnd + 4], "moov", 4) == 0);
  /* saiz version 1 really is used in fragment 1 */
  size_t saiz = findBox(file, "saiz", findBox(file, "moof"));
  saiz        = findBox(file, "saiz", saiz + 8);
  REQUIRE(saiz != (size_t)-1);
  CHECK(file[saiz + 8] == 1);
  bool saie = false;
  for(size_t p = 16; p + 4 <= ftypEnd; p += 4)
    saie = saie || std::memcmp(&file[p], "saie", 4) == 0;
  CHECK(saie);

  Reader r(path);
  for(u32 i = 0; i < 6; i++)
  {
    ISOCencSampleInfo got;
    REQUIRE(ISOGetSampleEncryption(r.media, i + 1, &got) == MP4NoErr);
    REQUIRE(got.subsampleCount == subsOf[i].size());
    ISOFreeCencSampleInfo(&got);
  }
  std::remove(path.c_str());
}
