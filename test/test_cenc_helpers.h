/* Small helpers shared by the test_cenc_*.cpp regression tests (header only). */
#pragma once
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

namespace cencit
{
typedef std::vector<u8> Bytes;
static const u32 FOURCC_AV2E = MP4_FOUR_CHAR_CODE('a', 'v', '2', 'E');

inline Bytes readFile(const std::string &path)
{
  std::ifstream f(path, std::ios::binary);
  return Bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}
inline u32 be32(const Bytes &b, size_t o)
{
  return ((u32)b[o] << 24) | ((u32)b[o + 1] << 16) | ((u32)b[o + 2] << 8) | b[o + 3];
}
inline size_t findBox(const Bytes &b, const char *type, size_t from = 0)
{
  for(size_t i = from + 4; i + 4 <= b.size(); i++)
    if(std::memcmp(&b[i], type, 4) == 0) return i - 4;
  return (size_t)-1;
}
inline ISOCencKeyInfo ivKey(u8 kid, u32 ivSize, u8 fill)
{
  ISOCencKeyInfo k;
  std::memset(&k, 0, sizeof(k));
  std::memset(k.KID, kid, 16);
  k.perSampleIVSize = ivSize;
  std::memset(k.IV, fill, ivSize);
  return k;
}
inline ISOCencTrackDefaults defaultsFor(const ISOCencKeyInfo &k, u32 crypt, u32 skip)
{
  ISOCencTrackDefaults d;
  std::memset(&d, 0, sizeof(d));
  d.isProtected     = 1;
  d.perSampleIVSize = k.perSampleIVSize;
  d.cryptByteBlock  = crypt;
  d.skipByteBlock   = skip;
  std::memcpy(d.KID, k.KID, 16);
  d.constantIVSize = k.constantIVSize;
  std::memcpy(d.constantIV, k.constantIV, 16);
  return d;
}
inline MP4Handle u32Handle(u32 v)
{
  MP4Handle h = NULL;
  MP4NewHandle(4, &h);
  std::memcpy(*h, &v, 4);
  return h;
}
/* adds one sample of `size` bytes plus its encryption info; entryH may be NULL */
inline void addSample(MP4Media media, MP4Handle entryH, u32 size, const ISOCencSampleInfo &info)
{
  MP4Handle dataH = NULL, sizeH = u32Handle(size), durH = u32Handle(40);
  REQUIRE(MP4NewHandle(size, &dataH) == MP4NoErr);
  std::memset(*dataH, 0x55, size);
  REQUIRE(MP4AddMediaSamples(media, dataH, 1, durH, sizeH, entryH, NULL, NULL) == MP4NoErr);
  REQUIRE(ISOAddSampleEncryption(media, &info) == MP4NoErr);
  MP4DisposeHandle(dataH);
  MP4DisposeHandle(sizeH);
  MP4DisposeHandle(durH);
}
inline ISOCencSampleInfo infoOf(std::vector<ISOCencKeyInfo> &keys,
                                std::vector<ISOCencSubsample> &subs, bool prot = true)
{
  ISOCencSampleInfo i;
  std::memset(&i, 0, sizeof(i));
  i.isProtected    = prot;
  i.keyCount       = (u32)keys.size();
  i.keys           = keys.empty() ? NULL : &keys[0];
  i.subsampleCount = (u32)subs.size();
  i.subsamples     = subs.empty() ? NULL : &subs[0];
  return i;
}
inline ISOCencSubsample sub(u32 key, u32 clear, u32 prot)
{
  ISOCencSubsample s;
  s.keyIndex       = key;
  s.clearBytes     = clear;
  s.protectedBytes = prot;
  return s;
}
struct Writer
{
  MP4Movie moov  = NULL;
  MP4Track trak  = NULL;
  MP4Media media = NULL;
  std::vector<MP4Handle> entries;
  Writer()
  {
    REQUIRE(MP4NewMovie(&moov, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff) == MP4NoErr);
    REQUIRE(MP4NewMovieTrack(moov, MP4NewTrackIsVisual, &trak) == MP4NoErr);
    REQUIRE(MP4NewTrackMedia(trak, &media, MP4VisualHandlerType, 1000, NULL) == MP4NoErr);
    REQUIRE(ISOSetMovieBrand(moov, ISOISOBrand, 1) == MP4NoErr);
  }
  /* returns the handle of a new protected sample entry */
  MP4Handle addEntry(const char *scheme, const ISOCencKeyInfo &k, u32 crypt, u32 skip)
  {
    MP4Handle h = NULL;
    REQUIRE(MP4NewHandle(0, &h) == MP4NoErr);
    REQUIRE(ISONewGeneralSampleDescription(trak, h, 1, FOURCC_AV2E, NULL) == MP4NoErr);
    ISOCencTrackDefaults d = defaultsFor(k, crypt, skip);
    REQUIRE(ISOProtectSampleEntry(h, MP4VisualHandlerType,
                                  MP4_FOUR_CHAR_CODE(scheme[0], scheme[1], scheme[2], scheme[3]),
                                  0x00010000, &d) == MP4NoErr);
    entries.push_back(h);
    return h;
  }
  void startFragment(u32 sampleDescriptionIndex)
  {
    REQUIRE(ISOStartMovieFragment(moov) == MP4NoErr);
    MP4MediaAtomPtr mdia         = (MP4MediaAtomPtr)media;
    MP4TrackFragmentAtomPtr traf = (MP4TrackFragmentAtomPtr)mdia->information;
    ((MP4TrackFragmentHeaderAtomPtr)traf->tfhd)->sample_description_index = sampleDescriptionIndex;
  }
  ~Writer()
  {
    for(size_t i = 0; i < entries.size(); i++)
      MP4DisposeHandle(entries[i]);
    MP4DisposeMovie(moov);
  }
};
struct Reader
{
  MP4Movie moov  = NULL;
  MP4Media media = NULL;
  explicit Reader(const std::string &path)
  {
    MP4Track trak;
    REQUIRE(MP4OpenMovieFile(&moov, path.c_str(), MP4OpenMovieNormal) == MP4NoErr);
    REQUIRE(MP4GetMovieIndTrack(moov, 1, &trak) == MP4NoErr);
    REQUIRE(MP4GetTrackMedia(trak, &media) == MP4NoErr);
  }
  ~Reader() { MP4DisposeMovie(moov); }
};
} // namespace cencit
