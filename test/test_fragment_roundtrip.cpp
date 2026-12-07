/**
 * @file test_fragment_roundtrip.cpp
 * @brief Fragmented files: sample description selection, signed composition offsets, sync
 *        samples and data offsets survive writing, reading and merging fragments.
 */

#include <catch.hpp>
#include <ISOMovies.h>
extern "C"
{
#include <MP4Atoms.h>
}
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace
{
const u32 TIMESCALE = 1000;
const u32 FOURCC_T1 = MP4_FOUR_CHAR_CODE('t', 's', 't', '1');
const u32 FOURCC_T2 = MP4_FOUR_CHAR_CODE('t', 's', 't', '2');

struct Sample
{
  u32 entry; /* 1-based sample description index */
  s32 ctsOffset;
  bool sync;
  std::vector<u8> payload;
};

MP4Handle newU32Handle(const std::vector<u32> &v)
{
  MP4Handle h = NULL;
  MP4NewHandle((u32)(v.size() * sizeof(u32)), &h);
  if(!v.empty()) std::memcpy(*h, v.data(), v.size() * sizeof(u32));
  return h;
}

/* Adds samples in one call. entryH selects the sample description for the call. */
void addSamples(ISOMedia media, const std::vector<Sample> &s, MP4Handle entryH)
{
  std::vector<u32> sizes, durations, offsets, syncs;
  std::vector<u8> data;
  for(size_t i = 0; i < s.size(); i++)
  {
    sizes.push_back((u32)s[i].payload.size());
    durations.push_back(40);
    offsets.push_back((u32)s[i].ctsOffset);
    if(s[i].sync) syncs.push_back((u32)i + 1);
    data.insert(data.end(), s[i].payload.begin(), s[i].payload.end());
  }
  MP4Handle dataH = NULL;
  MP4NewHandle((u32)data.size(), &dataH);
  std::memcpy(*dataH, data.data(), data.size());
  MP4Handle sizesH = newU32Handle(sizes), durH = newU32Handle(durations),
            offH = newU32Handle(offsets), syncH = newU32Handle(syncs);
  REQUIRE(MP4AddMediaSamples(media, dataH, (u32)s.size(), durH, sizesH, entryH, offH, syncH) ==
          MP4NoErr);
  MP4DisposeHandle(dataH);
  MP4DisposeHandle(sizesH);
  MP4DisposeHandle(durH);
  MP4DisposeHandle(offH);
  MP4DisposeHandle(syncH);
}

std::vector<u8> readFile(const std::string &path)
{
  std::ifstream f(path, std::ios::binary);
  return std::vector<u8>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

u32 be32(const std::vector<u8> &b, size_t o)
{
  return ((u32)b[o] << 24) | ((u32)b[o + 1] << 16) | ((u32)b[o + 2] << 8) | b[o + 3];
}

/* Returns the offset of the first box of the given type at or after `from`, or npos. */
size_t findBox(const std::vector<u8> &b, const char *type, size_t from = 0)
{
  for(size_t i = from + 4; i + 4 <= b.size(); i++)
    if(std::memcmp(&b[i], type, 4) == 0) return i - 4;
  return (size_t)-1;
}

const std::vector<Sample> kFrag1 = {
  {1, 80, true, {0xA0, 0x01}}, {1, -40, false, {0xA0, 0x02, 0x02}}, {1, 0, false, {0xA0, 0x03}}};
const std::vector<Sample> kFrag2 = {
  {2, 0, true, {0xB0, 0x01, 0x01}}, {2, 40, false, {0xB0, 0x02}}, {2, -80, false, {0xB0, 0x03}}};
/* all sync samples, after fragments that already created the sync sample table */
const std::vector<Sample> kFrag3 = {{2, 0, true, {0xC0, 0x01}}, {2, 0, true, {0xC0, 0x02, 0x02}}};

void checkSamples(const std::string &path)
{
  std::vector<Sample> all = kFrag1;
  all.insert(all.end(), kFrag2.begin(), kFrag2.end());
  all.insert(all.end(), kFrag3.begin(), kFrag3.end());
  MP4Movie moov;
  MP4Track trak;
  MP4Media media;
  u32 count = 0;
  REQUIRE(MP4OpenMovieFile(&moov, path.c_str(), MP4OpenMovieNormal) == MP4NoErr);
  REQUIRE(MP4GetMovieIndTrack(moov, 1, &trak) == MP4NoErr);
  REQUIRE(MP4GetTrackMedia(trak, &media) == MP4NoErr);
  REQUIRE(MP4GetMediaSampleCount(media, &count) == MP4NoErr);
  REQUIRE(count == all.size());
  for(u32 i = 0; i < count; i++)
  {
    CAPTURE(i + 1);
    MP4Handle sampleH = NULL;
    MP4NewHandle(0, &sampleH);
    u32 size = 0, flags = 0, descIdx = 0;
    u64 dts = 0, dur = 0;
    s32 ctsOffset = 0;
    REQUIRE(MP4GetIndMediaSample(media, i + 1, sampleH, &size, &dts, &ctsOffset, &dur, &flags,
                                 &descIdx) == MP4NoErr);
    CHECK(descIdx == all[i].entry);
    CHECK(ctsOffset == all[i].ctsOffset);
    CHECK(((flags & MP4MediaSampleNotSync) == 0) == all[i].sync);
    REQUIRE(size == all[i].payload.size());
    CHECK(std::memcmp(*sampleH, all[i].payload.data(), size) == 0);
    MP4DisposeHandle(sampleH);
  }
  MP4DisposeMovie(moov);
}

void startFragment(MP4Movie moov, MP4Media media, u32 descIdx)
{
  REQUIRE(ISOStartMovieFragment(moov) == MP4NoErr);
  MP4MediaAtomPtr mdia         = (MP4MediaAtomPtr)media;
  MP4TrackFragmentAtomPtr traf = (MP4TrackFragmentAtomPtr)mdia->information;
  ((MP4TrackFragmentHeaderAtomPtr)traf->tfhd)->sample_description_index = descIdx;
}

void writeFragmentedFile(const std::string &path)
{
  MP4Movie moov;
  MP4Track trak;
  MP4Media media;
  MP4Handle entry1H = NULL, entry2H = NULL;
  REQUIRE(MP4NewMovie(&moov, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff) == MP4NoErr);
  REQUIRE(MP4NewMovieTrack(moov, MP4NewTrackIsVisual, &trak) == MP4NoErr);
  REQUIRE(MP4NewTrackMedia(trak, &media, MP4VisualHandlerType, TIMESCALE, NULL) == MP4NoErr);
  REQUIRE(MP4NewHandle(0, &entry1H) == MP4NoErr);
  REQUIRE(MP4NewHandle(0, &entry2H) == MP4NoErr);
  REQUIRE(MP4UseSignedCompositionTimeOffsets(media) == MP4NoErr);
  REQUIRE(MP4BeginMediaEdits(media) == MP4NoErr);
  REQUIRE(ISONewGeneralSampleDescription(trak, entry1H, 1, FOURCC_T1, NULL) == MP4NoErr);
  REQUIRE(ISONewGeneralSampleDescription(trak, entry2H, 1, FOURCC_T2, NULL) == MP4NoErr);
  REQUIRE(ISOSetTrackFragmentDefaults(trak, 40, 2, 1, 0) == MP4NoErr);
  REQUIRE(MP4AddMediaSamples(media, NULL, 0, NULL, NULL, entry1H, NULL, NULL) == MP4NoErr);
  REQUIRE(MP4AddMediaSamples(media, NULL, 0, NULL, NULL, entry2H, NULL, NULL) == MP4NoErr);
  REQUIRE(MP4EndMediaEdits(media) == MP4NoErr);

  startFragment(moov, media, 1);
  addSamples(media, kFrag1, NULL);
  startFragment(moov, media, 2);
  addSamples(media, kFrag2, NULL);
  startFragment(moov, media, 2);
  addSamples(media, kFrag3, NULL);
  REQUIRE(MP4WriteMovieToFile(moov, path.c_str()) == MP4NoErr);
  MP4DisposeMovie(moov);
}
} // namespace

TEST_CASE("fragmented file round trip", "[fragments]")
{
  const std::string path = "test_fragment_roundtrip.mp4";
  writeFragmentedFile(path);

  SECTION("fragment header offsets are relative to the moof")
  {
    const std::vector<u8> bytes = readFile(path);
    REQUIRE(!bytes.empty());
    size_t moof = findBox(bytes, "moof");
    REQUIRE(moof != (size_t)-1);
    int seen = 0;
    while(moof != (size_t)-1)
    {
      size_t tfhd = findBox(bytes, "tfhd", moof);
      REQUIRE(tfhd != (size_t)-1);
      u32 flags = be32(bytes, tfhd + 8) & 0xffffff;
      CHECK((flags & 0x000001) == 0);        /* no base-data-offset */
      CHECK((flags & 0x020000) == 0x020000); /* default-base-is-moof */
      size_t trun = findBox(bytes, "trun", moof);
      REQUIRE(trun != (size_t)-1);
      u32 trunFlags = be32(bytes, trun + 8) & 0xffffff;
      CHECK((trunFlags & 0x000001) == 0x000001); /* data-offset-present */
      u32 dataOffset = be32(bytes, trun + 16);
      u32 moofSize   = be32(bytes, moof);
      /* the first sample sits right after the mdat header that follows the moof */
      CHECK(dataOffset == moofSize + 8);
      seen++;
      moof = findBox(bytes, "moof", moof + moofSize);
    }
    CHECK(seen == 3);
  }

  SECTION("read back the fragmented file") { checkSamples(path); }

  SECTION("defragmented file keeps samples, sync flags and signed composition offsets")
  {
    const std::string out = "test_fragment_roundtrip_defrag.mp4";
    MP4Movie moov;
    REQUIRE(MP4OpenMovieFile(&moov, path.c_str(), MP4OpenMovieNormal) == MP4NoErr);
    REQUIRE(MP4WriteMovieToFile(moov, out.c_str()) == MP4NoErr);
    MP4DisposeMovie(moov);
    checkSamples(out);
    const std::vector<u8> bytes = readFile(out);
    size_t ctts                 = findBox(bytes, "ctts");
    REQUIRE(ctts != (size_t)-1);
    CHECK(bytes[ctts + 8] == 1); /* version 1: signed offsets */
    std::remove(out.c_str());
  }

  std::remove(path.c_str());
}
