/**
 * @file test_cenc_robustness.cpp
 * @brief Error paths and ownership of the CENC writer and readers. Most cases are only observable
 * in AddressSanitizer or valgrind builds.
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
typedef std::vector<u8> Bytes;
const u32 FOURCC_AV2E = MP4_FOUR_CHAR_CODE('a', 'v', '2', 'E');
const u32 FOURCC_CENC = MP4_FOUR_CHAR_CODE('c', 'e', 'n', 'c');

Bytes readFile(const std::string &p)
{
  std::ifstream f(p, std::ios::binary);
  return Bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}
void writeFile(const std::string &p, const Bytes &b)
{
  std::ofstream f(p, std::ios::binary);
  if(!b.empty()) f.write((const char *)&b[0], (std::streamsize)b.size());
}
void put32(Bytes &b, u32 v)
{
  b.push_back((u8)(v >> 24));
  b.push_back((u8)(v >> 16));
  b.push_back((u8)(v >> 8));
  b.push_back((u8)v);
}
void putType(Bytes &b, const char *t) { b.insert(b.end(), t, t + 4); }
size_t findBox(const Bytes &b, const char *type, size_t from = 0)
{
  for(size_t i = from + 4; i + 4 <= b.size(); i++)
    if(std::memcmp(&b[i], type, 4) == 0) return i - 4;
  return (size_t)-1;
}
void set32(Bytes &b, size_t at, u32 v)
{
  b[at]     = (u8)(v >> 24);
  b[at + 1] = (u8)(v >> 16);
  b[at + 2] = (u8)(v >> 8);
  b[at + 3] = (u8)v;
}
u32 get32(const Bytes &b, size_t at)
{
  return ((u32)b[at] << 24) | ((u32)b[at + 1] << 16) | ((u32)b[at + 2] << 8) | b[at + 3];
}

Bytes ftyp()
{
  Bytes b;
  put32(b, 24);
  putType(b, "ftyp");
  putType(b, "mp42");
  put32(b, 0);
  putType(b, "mp42");
  putType(b, "isom");
  return b;
}

MP4Handle u32Handle(u32 v)
{
  MP4Handle h = NULL;
  MP4NewHandle(4, &h);
  std::memcpy(*h, &v, 4);
  return h;
}

/* A small protected file: 3 samples, one of them unprotected (seig), a pssh; flat or fragmented. */
void makeFile(const std::string &path, bool fragmented)
{
  MP4Movie moov;
  MP4Track trak;
  MP4Media media;
  MP4Handle entryH;
  ISOCencTrackDefaults d;
  ISOCencKeyInfo key;
  ISOCencSubsample subs[1] = {{1, 2, 16}};
  ISOCencSampleInfo prot;
  ISOCencSampleInfo clear;
  const u8 sys[16] = {0xED, 0xEF, 0x8B, 0xA9, 0x79, 0xD6, 0x4A, 0xCE,
                      0xA3, 0xC8, 0x27, 0xDC, 0xD5, 0x1D, 0x21, 0xED};

  std::memset(&d, 0, sizeof(d));
  d.isProtected     = 1;
  d.perSampleIVSize = 8;
  std::memset(d.KID, 0x11, 16);
  std::memset(&key, 0, sizeof(key));
  std::memcpy(key.KID, d.KID, 16);
  key.perSampleIVSize = 8;
  std::memset(key.IV, 0x31, 8);
  std::memset(&prot, 0, sizeof(prot));
  prot.isProtected    = 1;
  prot.keyCount       = 1;
  prot.keys           = &key;
  prot.subsampleCount = 1;
  prot.subsamples     = subs;
  std::memset(&clear, 0, sizeof(clear));

  REQUIRE(MP4NewMovie(&moov, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff) == MP4NoErr);
  REQUIRE(MP4NewMovieTrack(moov, MP4NewTrackIsVisual, &trak) == MP4NoErr);
  REQUIRE(MP4NewTrackMedia(trak, &media, MP4VisualHandlerType, 1000, NULL) == MP4NoErr);
  REQUIRE(MP4NewHandle(0, &entryH) == MP4NoErr);
  REQUIRE(ISONewGeneralSampleDescription(trak, entryH, 1, FOURCC_AV2E, NULL) == MP4NoErr);
  REQUIRE(ISOProtectSampleEntry(entryH, MP4VisualHandlerType, FOURCC_CENC, 0x10000, &d) ==
          MP4NoErr);
  REQUIRE(ISOAddPSSH(moov, sys, 0, NULL, NULL) == MP4NoErr);
  if(fragmented) REQUIRE(ISOSetTrackFragmentDefaults(trak, 40, 8, 1, 0) == MP4NoErr);
  REQUIRE(MP4BeginMediaEdits(media) == MP4NoErr);
  if(fragmented)
  {
    REQUIRE(MP4AddMediaSamples(media, NULL, 0, NULL, NULL, entryH, NULL, NULL) == MP4NoErr);
    REQUIRE(MP4EndMediaEdits(media) == MP4NoErr);
    REQUIRE(ISOStartMovieFragment(moov) == MP4NoErr);
    MP4MediaAtomPtr mdia         = (MP4MediaAtomPtr)media;
    MP4TrackFragmentAtomPtr traf = (MP4TrackFragmentAtomPtr)mdia->information;
    ((MP4TrackFragmentHeaderAtomPtr)traf->tfhd)->sample_description_index = 1;
  }
  for(int i = 0; i < 3; i++)
  {
    MP4Handle dataH, sizeH = u32Handle(40), durH = u32Handle(40);
    REQUIRE(MP4NewHandle(40, &dataH) == MP4NoErr);
    std::memset(*dataH, 0x77, 40);
    REQUIRE(MP4AddMediaSamples(media, dataH, 1, durH, sizeH, fragmented ? NULL : entryH, NULL,
                               NULL) == MP4NoErr);
    key.IV[0] = (u8)i;
    REQUIRE(ISOAddSampleEncryption(media, i == 1 ? &clear : &prot) == MP4NoErr);
    MP4DisposeHandle(dataH);
    MP4DisposeHandle(sizeH);
    MP4DisposeHandle(durH);
  }
  if(!fragmented) REQUIRE(MP4EndMediaEdits(media) == MP4NoErr);
  REQUIRE(MP4WriteMovieToFile(moov, path.c_str()) == MP4NoErr);
  MP4DisposeHandle(entryH);
  MP4DisposeMovie(moov);
}

/* Opens a file and touches everything the CENC readers touch. Returns the open error. */
MP4Err readAll(const std::string &path)
{
  MP4Movie moov = NULL;
  MP4Err err    = MP4OpenMovieFile(&moov, path.c_str(), MP4OpenMovieNormal);
  if(err != MP4NoErr || moov == NULL) return err ? err : MP4BadDataErr;
  u32 psshCount = 0;
  if(((MP4PrivateMovieRecordPtr)moov)->moovAtomPtr != NULL)
  {
    ISOGetPSSHCount(moov, &psshCount);
    MP4Track trak;
    MP4Media media;
    if(MP4GetMovieIndTrack(moov, 1, &trak) == MP4NoErr &&
       MP4GetTrackMedia(trak, &media) == MP4NoErr)
    {
      u32 n = 0;
      MP4GetMediaSampleCount(media, &n);
      for(u32 s = 1; s <= n && s < 100; s++)
      {
        ISOCencSampleInfo info;
        std::memset(&info, 0, sizeof(info));
        if(ISOGetSampleEncryption(media, s, &info) == MP4NoErr) ISOFreeCencSampleInfo(&info);
        MP4Handle h = NULL;
        u32 size = 0, sdi = 0, flags = 0;
        u64 dts = 0, dur = 0;
        s32 cts = 0;
        MP4NewHandle(0, &h);
        MP4GetIndMediaSample(media, s, h, &size, &dts, &cts, &dur, &flags, &sdi);
        MP4DisposeHandle(h);
      }
    }
  }
  MP4DisposeMovie(moov);
  return MP4NoErr;
}
} // namespace

TEST_CASE("a file without a moov box has no pssh and does not crash the pssh getters",
          "[malformed][pssh]")
{
  const std::string path = "test_malformed_ftyp_only.mp4";
  writeFile(path, ftyp());
  MP4Movie moov = NULL;
  if(MP4OpenMovieFile(&moov, path.c_str(), MP4OpenMovieNormal) == MP4NoErr)
  {
    u32 count = 77, kidCount;
    u8 sys[16];
    CHECK(ISOGetPSSHCount(moov, &count) != MP4NoErr);
    CHECK(ISOGetIndPSSH(moov, 0, sys, &kidCount, NULL, NULL) != MP4NoErr);
    MP4DisposeMovie(moov);
  }
  std::remove(path.c_str());
}

TEST_CASE("ISOProtectSampleEntry refuses a media type that does not match the entry",
          "[malformed][protect]")
{
  MP4Movie moov;
  MP4Track trak;
  MP4Media media;
  MP4Handle entryH;
  ISOCencTrackDefaults d;
  std::memset(&d, 0, sizeof(d));
  d.isProtected     = 1;
  d.perSampleIVSize = 8;
  REQUIRE(MP4NewMovie(&moov, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff) == MP4NoErr);
  REQUIRE(MP4NewMovieTrack(moov, MP4NewTrackIsVisual, &trak) == MP4NoErr);
  REQUIRE(MP4NewTrackMedia(trak, &media, MP4VisualHandlerType, 1000, NULL) == MP4NoErr);
  REQUIRE(MP4NewHandle(0, &entryH) == MP4NoErr);
  REQUIRE(ISONewGeneralSampleDescription(trak, entryH, 1, FOURCC_AV2E, NULL) == MP4NoErr);
  CHECK(ISOProtectSampleEntry(entryH, MP4AudioHandlerType, FOURCC_CENC, 0x10000, &d) != MP4NoErr);
  MP4DisposeHandle(entryH);
  MP4DisposeMovie(moov);
}

TEST_CASE("a track with a protected and an unprotected sample entry can be written and read back",
          "[cenc][sai][mixed-entries]")
{
  const std::string path = "test_mixed_entries.mp4";
  MP4Movie moov;
  MP4Track trak;
  MP4Media media;
  MP4Handle protectedH, clearH;
  ISOCencTrackDefaults d;
  ISOCencKeyInfo key;
  ISOCencSubsample subs[1] = {{1, 2, 16}};
  ISOCencSampleInfo prot, clear;
  std::memset(&d, 0, sizeof(d));
  d.isProtected     = 1;
  d.perSampleIVSize = 8;
  std::memset(d.KID, 0x11, 16);
  std::memset(&key, 0, sizeof(key));
  std::memcpy(key.KID, d.KID, 16);
  key.perSampleIVSize = 8;
  std::memset(&prot, 0, sizeof(prot));
  prot.isProtected    = 1;
  prot.keyCount       = 1;
  prot.keys           = &key;
  prot.subsampleCount = 1;
  prot.subsamples     = subs;
  std::memset(&clear, 0, sizeof(clear));

  REQUIRE(MP4NewMovie(&moov, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff) == MP4NoErr);
  REQUIRE(MP4NewMovieTrack(moov, MP4NewTrackIsVisual, &trak) == MP4NoErr);
  REQUIRE(MP4NewTrackMedia(trak, &media, MP4VisualHandlerType, 1000, NULL) == MP4NoErr);
  REQUIRE(MP4NewHandle(0, &protectedH) == MP4NoErr);
  REQUIRE(ISONewGeneralSampleDescription(trak, protectedH, 1, FOURCC_AV2E, NULL) == MP4NoErr);
  REQUIRE(ISOProtectSampleEntry(protectedH, MP4VisualHandlerType, FOURCC_CENC, 0x10000, &d) ==
          MP4NoErr);
  REQUIRE(MP4NewHandle(0, &clearH) == MP4NoErr);
  REQUIRE(ISONewGeneralSampleDescription(trak, clearH, 1, FOURCC_AV2E, NULL) == MP4NoErr);
  REQUIRE(MP4BeginMediaEdits(media) == MP4NoErr);
  const u32 which[4] = {0, 1, 0, 1}; /* protected, clear, protected, clear entry */
  for(int i = 0; i < 4; i++)
  {
    MP4Handle dataH, sizeH = u32Handle(40), durH = u32Handle(40);
    REQUIRE(MP4NewHandle(40, &dataH) == MP4NoErr);
    std::memset(*dataH, 0x77, 40);
    REQUIRE(MP4AddMediaSamples(media, dataH, 1, durH, sizeH, which[i] ? clearH : protectedH, NULL,
                               NULL) == MP4NoErr);
    key.IV[0] = (u8)(i + 1);
    REQUIRE(ISOAddSampleEncryption(media, which[i] ? &clear : &prot) == MP4NoErr);
    MP4DisposeHandle(dataH);
    MP4DisposeHandle(sizeH);
    MP4DisposeHandle(durH);
  }
  REQUIRE(MP4EndMediaEdits(media) == MP4NoErr);
  REQUIRE(MP4WriteMovieToFile(moov, path.c_str()) == MP4NoErr);
  MP4DisposeHandle(protectedH);
  MP4DisposeHandle(clearH);
  MP4DisposeMovie(moov);

  MP4Movie rd;
  MP4Track rtrak;
  MP4Media rmedia;
  REQUIRE(MP4OpenMovieFile(&rd, path.c_str(), MP4OpenMovieNormal) == MP4NoErr);
  REQUIRE(MP4GetMovieIndTrack(rd, 1, &rtrak) == MP4NoErr);
  REQUIRE(MP4GetTrackMedia(rtrak, &rmedia) == MP4NoErr);
  for(u32 s = 1; s <= 4; s++)
  {
    CAPTURE(s);
    ISOCencSampleInfo info;
    std::memset(&info, 0, sizeof(info));
    REQUIRE(ISOGetSampleEncryption(rmedia, s, &info) == MP4NoErr);
    if(which[s - 1]) CHECK(info.isProtected == 0);
    else
    {
      CHECK(info.isProtected == 1);
      REQUIRE(info.keyCount == 1);
      CHECK(info.keys[0].IV[0] == (u8)s);
      CHECK(info.subsampleCount == 1);
    }
    ISOFreeCencSampleInfo(&info);
  }
  MP4DisposeMovie(rd);
  std::remove(path.c_str());
}

TEST_CASE("a sample entry with two sinf boxes is read without leaking the first one",
          "[malformed][protect]")
{
  const std::string path = "test_malformed_two_sinf.mp4";
  makeFile(path, false);
  const Bytes file = readFile(path);
  size_t at[7];
  const char *chain[7] = {"moov", "trak", "mdia", "minf", "stbl", "stsd", "encv"};
  size_t from          = 0;
  for(int i = 0; i < 7; i++)
  {
    at[i] = findBox(file, chain[i], from);
    REQUIRE(at[i] != (size_t)-1);
    from = at[i];
  }
  const size_t sinf = findBox(file, "sinf", at[6]);
  REQUIRE(sinf != (size_t)-1);
  const u32 len = get32(file, sinf);
  Bytes b       = file;
  b.insert(b.begin() + (long)(sinf + len), file.begin() + (long)sinf,
           file.begin() + (long)(sinf + len));
  for(int i = 0; i < 7; i++)
    set32(b, at[i], get32(b, at[i]) + len);
  writeFile(path, b);
  CHECK(readAll(path) == MP4NoErr); /* under LeakSanitizer the first sinf used to be lost */
  std::remove(path.c_str());
}
