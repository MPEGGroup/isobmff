/**
 * @file test_cenc_protection.cpp
 * @brief Protecting sample entries (sinf/tenc) and movie-level pssh boxes.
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
const u32 FOURCC_AV2E = MP4_FOUR_CHAR_CODE('a', 'v', '2', 'E');
const u32 FOURCC_CBCS = MP4_FOUR_CHAR_CODE('c', 'b', 'c', 's');
const u32 FOURCC_CENC = MP4_FOUR_CHAR_CODE('c', 'e', 'n', 'c');

std::vector<u8> handleBytes(MP4Handle h)
{
  u32 size = 0;
  MP4GetHandleSize(h, &size);
  return std::vector<u8>((u8 *)*h, (u8 *)*h + size);
}

size_t find(const std::vector<u8> &b, const char *type)
{
  for(size_t i = 0; i + 4 <= b.size(); i++)
    if(std::memcmp(&b[i], type, 4) == 0) return i;
  return (size_t)-1;
}

ISOCencTrackDefaults cbcsDefaults()
{
  ISOCencTrackDefaults d;
  std::memset(&d, 0, sizeof(d));
  d.isProtected    = 1;
  d.cryptByteBlock = 1;
  d.skipByteBlock  = 9;
  d.constantIVSize = 16;
  for(int i = 0; i < 16; i++)
  {
    d.KID[i]        = (u8)(0x10 + i);
    d.constantIV[i] = (u8)(0xA0 + i);
  }
  return d;
}

/* Creates a movie with one track whose single entry is of the given type. */
struct Fixture
{
  MP4Movie moov    = NULL;
  MP4Track trak    = NULL;
  MP4Media media   = NULL;
  MP4Handle entryH = NULL;

  Fixture(u32 mediaType, u32 entryType)
  {
    REQUIRE(MP4NewMovie(&moov, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff) == MP4NoErr);
    REQUIRE(MP4NewMovieTrack(
              moov, mediaType == MP4VisualHandlerType ? MP4NewTrackIsVisual : MP4NewTrackIsAudio,
              &trak) == MP4NoErr);
    REQUIRE(MP4NewTrackMedia(trak, &media, mediaType, 1000, NULL) == MP4NoErr);
    REQUIRE(MP4NewHandle(0, &entryH) == MP4NoErr);
    REQUIRE(ISONewGeneralSampleDescription(trak, entryH, 1, entryType, NULL) == MP4NoErr);
  }
  ~Fixture()
  {
    MP4DisposeHandle(entryH);
    MP4DisposeMovie(moov);
  }
  /* Attaches the entry with one sample and writes the movie. */
  void write(const std::string &path)
  {
    MP4Handle dataH, sizeH, durH;
    u32 size = 4, dur = 40;
    REQUIRE(MP4NewHandle(4, &dataH) == MP4NoErr);
    std::memset(*dataH, 0x55, 4);
    REQUIRE(MP4NewHandle(4, &sizeH) == MP4NoErr);
    std::memcpy(*sizeH, &size, 4);
    REQUIRE(MP4NewHandle(4, &durH) == MP4NoErr);
    std::memcpy(*durH, &dur, 4);
    REQUIRE(MP4BeginMediaEdits(media) == MP4NoErr);
    REQUIRE(MP4AddMediaSamples(media, dataH, 1, durH, sizeH, entryH, NULL, NULL) == MP4NoErr);
    REQUIRE(MP4EndMediaEdits(media) == MP4NoErr);
    REQUIRE(MP4WriteMovieToFile(moov, path.c_str()) == MP4NoErr);
    MP4DisposeHandle(dataH);
    MP4DisposeHandle(sizeH);
    MP4DisposeHandle(durH);
  }
};
} // namespace

TEST_CASE("ISOProtectSampleEntry writes a sinf with frma, schm and schi/tenc", "[cenc][protect]")
{
  MP4Movie moov;
  MP4Track trak;
  MP4Media media;
  MP4Handle entryH = NULL;
  REQUIRE(MP4NewMovie(&moov, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff) == MP4NoErr);
  REQUIRE(MP4NewMovieTrack(moov, MP4NewTrackIsVisual, &trak) == MP4NoErr);
  REQUIRE(MP4NewTrackMedia(trak, &media, MP4VisualHandlerType, 1000, NULL) == MP4NoErr);
  REQUIRE(MP4NewHandle(0, &entryH) == MP4NoErr);
  REQUIRE(ISONewGeneralSampleDescription(trak, entryH, 1, FOURCC_AV2E, NULL) == MP4NoErr);

  ISOCencTrackDefaults d = cbcsDefaults();
  REQUIRE(ISOProtectSampleEntry(entryH, MP4VisualHandlerType, FOURCC_CBCS, 0x00010000, &d) ==
          MP4NoErr);

  const std::vector<u8> bytes = handleBytes(entryH);
  CHECK(std::memcmp(&bytes[4], "encv", 4) == 0);

  const std::vector<u8> expected = {
    0,    0,    0,    0x61, 's',  'i',  'n',  'f',                         /* sinf, 97 bytes */
    0,    0,    0,    12,   'f',  'r',  'm',  'a',  'a',  'v',  '2',  'E', /* frma */
    0,    0,    0,    20,   's',  'c',  'h',  'm',  0,    0,    0,    0,    'c',  'b',
    'c',  's',  0,    1,    0,    0,    0,    0,    0,    0x39, 's',  'c',  'h',  'i', /* schi */
    0,    0,    0,    0x31, 't',  'e',  'n',  'c',  1,    0,    0,    0,               /* tenc v1 */
    0,    0x19, 1,    0, /* pattern 1:9, protected, IV 0 */
    0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D,
    0x1E, 0x1F, 16,   0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8, 0xA9, 0xAA,
    0xAB, 0xAC, 0xAD, 0xAE, 0xAF};
  const size_t at = find(bytes, "sinf");
  REQUIRE(at != (size_t)-1);
  REQUIRE(bytes.size() >= at - 4 + expected.size());
  CHECK(std::vector<u8>(bytes.begin() + at - 4, bytes.begin() + at - 4 + expected.size()) ==
        expected);
  MP4DisposeHandle(entryH);
  MP4DisposeMovie(moov);
}

TEST_CASE("ISOGetProtectionInfo reads back what a written file holds", "[cenc][protect]")
{
  const std::string path = "test_cenc_protection.mp4";
  ISOCencTrackDefaults d = cbcsDefaults();
  {
    Fixture f(MP4VisualHandlerType, FOURCC_AV2E);
    REQUIRE(ISOProtectSampleEntry(f.entryH, MP4VisualHandlerType, FOURCC_CBCS, 0x00010000, &d) ==
            MP4NoErr);
    f.write(path);
  }
  MP4Movie moov;
  MP4Track trak;
  MP4Media media;
  MP4Handle entryH;
  REQUIRE(MP4OpenMovieFile(&moov, path.c_str(), MP4OpenMovieNormal) == MP4NoErr);
  REQUIRE(MP4GetMovieIndTrack(moov, 1, &trak) == MP4NoErr);
  REQUIRE(MP4GetTrackMedia(trak, &media) == MP4NoErr);
  REQUIRE(MP4NewHandle(0, &entryH) == MP4NoErr);
  REQUIRE(MP4GetMediaSampleDescription(media, 1, entryH, NULL) == MP4NoErr);

  u32 orig = 0, scheme = 0, version = 0;
  ISOCencTrackDefaults got;
  REQUIRE(ISOGetProtectionInfo(entryH, &orig, &scheme, &version, &got) == MP4NoErr);
  CHECK(orig == FOURCC_AV2E);
  CHECK(scheme == FOURCC_CBCS);
  CHECK(version == 0x00010000);
  CHECK(got.isProtected == 1);
  CHECK(got.perSampleIVSize == 0);
  CHECK(got.cryptByteBlock == 1);
  CHECK(got.skipByteBlock == 9);
  CHECK(std::memcmp(got.KID, d.KID, 16) == 0);
  CHECK(got.constantIVSize == 16);
  CHECK(std::memcmp(got.constantIV, d.constantIV, 16) == 0);
  /* optional outputs may be omitted */
  CHECK(ISOGetProtectionInfo(entryH, &orig, NULL, NULL, NULL) == MP4NoErr);

  MP4DisposeHandle(entryH);
  MP4DisposeMovie(moov);
  std::remove(path.c_str());
}

TEST_CASE("ISOProtectSampleEntry protects audio entries with cenc and a per-sample IV",
          "[cenc][protect]")
{
  const u32 mp4a = MP4_FOUR_CHAR_CODE('o', 'p', 'u', 's');
  Fixture f(MP4AudioHandlerType, mp4a);
  ISOCencTrackDefaults d;
  std::memset(&d, 0, sizeof(d));
  d.isProtected     = 1;
  d.perSampleIVSize = 8;
  d.KID[0]          = 0x42;
  REQUIRE(ISOProtectSampleEntry(f.entryH, MP4AudioHandlerType, FOURCC_CENC, 0x00010000, &d) ==
          MP4NoErr);
  CHECK(std::memcmp(&handleBytes(f.entryH)[4], "enca", 4) == 0);

  u32 orig = 0, scheme = 0;
  ISOCencTrackDefaults got;
  REQUIRE(ISOGetProtectionInfo(f.entryH, &orig, &scheme, NULL, &got) == MP4NoErr);
  CHECK(orig == mp4a);
  CHECK(scheme == FOURCC_CENC);
  CHECK(got.perSampleIVSize == 8);
  CHECK(got.constantIVSize == 0);
  CHECK(got.KID[0] == 0x42);
}

TEST_CASE("ISOProtectSampleEntry rejects bad arguments and leaves the entry untouched",
          "[cenc][protect]")
{
  Fixture f(MP4VisualHandlerType, FOURCC_AV2E);
  const std::vector<u8> before = handleBytes(f.entryH);
  ISOCencTrackDefaults good    = cbcsDefaults();

  CHECK(ISOProtectSampleEntry(NULL, MP4VisualHandlerType, FOURCC_CBCS, 0x10000, &good) != MP4NoErr);
  CHECK(ISOProtectSampleEntry(f.entryH, MP4VisualHandlerType, FOURCC_CBCS, 0x10000, NULL) !=
        MP4NoErr);
  CHECK(ISOProtectSampleEntry(f.entryH, MP4TextHandlerType, FOURCC_CBCS, 0x10000, &good) !=
        MP4NoErr);
  CHECK(ISOProtectSampleEntry(f.entryH, MP4VisualHandlerType,
                              MP4_FOUR_CHAR_CODE('x', 'x', 'x', 'x'), 0x10000, &good) != MP4NoErr);

  ISOCencTrackDefaults bad = good;
  bad.perSampleIVSize      = 4;
  CHECK(ISOProtectSampleEntry(f.entryH, MP4VisualHandlerType, FOURCC_CBCS, 0x10000, &bad) !=
        MP4NoErr);
  bad                = good;
  bad.constantIVSize = 12;
  CHECK(ISOProtectSampleEntry(f.entryH, MP4VisualHandlerType, FOURCC_CBCS, 0x10000, &bad) !=
        MP4NoErr);
  bad                = good;
  bad.constantIVSize = 0; /* protected with no per-sample IV needs a constant IV */
  CHECK(ISOProtectSampleEntry(f.entryH, MP4VisualHandlerType, FOURCC_CBCS, 0x10000, &bad) !=
        MP4NoErr);
  bad                 = good;
  bad.perSampleIVSize = 8; /* constant IV with a per-sample IV */
  CHECK(ISOProtectSampleEntry(f.entryH, MP4VisualHandlerType, FOURCC_CBCS, 0x10000, &bad) !=
        MP4NoErr);
  bad                = good;
  bad.cryptByteBlock = 16;
  CHECK(ISOProtectSampleEntry(f.entryH, MP4VisualHandlerType, FOURCC_CBCS, 0x10000, &bad) !=
        MP4NoErr);
  /* pattern fields are only valid for cens and cbcs */
  CHECK(ISOProtectSampleEntry(f.entryH, MP4VisualHandlerType, FOURCC_CENC, 0x10000, &good) !=
        MP4NoErr);

  CHECK(handleBytes(f.entryH) == before);

  /* an entry cannot be protected twice */
  REQUIRE(ISOProtectSampleEntry(f.entryH, MP4VisualHandlerType, FOURCC_CBCS, 0x10000, &good) ==
          MP4NoErr);
  CHECK(ISOProtectSampleEntry(f.entryH, MP4VisualHandlerType, FOURCC_CBCS, 0x10000, &good) !=
        MP4NoErr);
}

TEST_CASE("ISOGetProtectionInfo reports an unprotected entry", "[cenc][protect]")
{
  Fixture f(MP4VisualHandlerType, FOURCC_AV2E);
  u32 orig = 0;
  CHECK(ISOGetProtectionInfo(f.entryH, &orig, NULL, NULL, NULL) == MP4NotFoundErr);
  CHECK(ISOGetProtectionInfo(f.entryH, NULL, NULL, NULL, NULL) != MP4NoErr);
}

TEST_CASE("pssh boxes round-trip through a written file", "[cenc][pssh]")
{
  const std::string path = "test_cenc_pssh.mp4";
  const u8 sys1[16]      = {0xED, 0xEF, 0x8B, 0xA9, 0x79, 0xD6, 0x4A, 0xCE,
                            0xA3, 0xC8, 0x27, 0xDC, 0xD5, 0x1D, 0x21, 0xED};
  const u8 sys2[16]      = {0x9A, 0x04, 0xF0, 0x79, 0x98, 0x40, 0x42, 0x86,
                            0xAB, 0x92, 0xE6, 0x5B, 0xE0, 0x88, 0x5F, 0x95};
  u8 kids[32];
  for(int i = 0; i < 32; i++)
    kids[i] = (u8)i;
  {
    Fixture f(MP4VisualHandlerType, FOURCC_AV2E);
    MP4Handle payload;
    REQUIRE(MP4NewHandle(5, &payload) == MP4NoErr);
    std::memcpy(*payload, "hello", 5);
    REQUIRE(ISOAddPSSH(f.moov, sys1, 0, NULL, payload) == MP4NoErr);
    REQUIRE(ISOAddPSSH(f.moov, sys2, 2, kids, NULL) == MP4NoErr);
    CHECK(ISOAddPSSH(f.moov, sys2, 1, NULL, NULL) != MP4NoErr);
    CHECK(ISOAddPSSH(NULL, sys2, 0, NULL, NULL) != MP4NoErr);
    MP4DisposeHandle(payload);
    f.write(path);
  }
  std::ifstream in(path, std::ios::binary);
  const std::vector<u8> file((std::istreambuf_iterator<char>(in)),
                             std::istreambuf_iterator<char>());
  /* v0 box: size 12 + 16 + 4 + 5 = 37 */
  const size_t p0 = find(file, "pssh");
  REQUIRE(p0 != (size_t)-1);
  CHECK(file[p0 - 1] == 37);
  CHECK(file[p0 + 4] == 0);

  MP4Movie moov;
  REQUIRE(MP4OpenMovieFile(&moov, path.c_str(), MP4OpenMovieNormal) == MP4NoErr);
  u32 count = 0;
  REQUIRE(ISOGetPSSHCount(moov, &count) == MP4NoErr);
  REQUIRE(count == 2);

  u8 sys[16];
  u32 kidCount = 99;
  MP4Handle kidsH, dataH;
  REQUIRE(MP4NewHandle(0, &kidsH) == MP4NoErr);
  REQUIRE(MP4NewHandle(0, &dataH) == MP4NoErr);
  REQUIRE(ISOGetIndPSSH(moov, 0, sys, &kidCount, kidsH, dataH) == MP4NoErr);
  CHECK(std::memcmp(sys, sys1, 16) == 0);
  CHECK(kidCount == 0);
  CHECK(handleBytes(kidsH).empty());
  CHECK(handleBytes(dataH) == std::vector<u8>({'h', 'e', 'l', 'l', 'o'}));

  REQUIRE(ISOGetIndPSSH(moov, 1, sys, &kidCount, kidsH, dataH) == MP4NoErr);
  CHECK(std::memcmp(sys, sys2, 16) == 0);
  CHECK(kidCount == 2);
  CHECK(handleBytes(kidsH) == std::vector<u8>(kids, kids + 32));
  CHECK(handleBytes(dataH).empty());

  CHECK(ISOGetIndPSSH(moov, 2, sys, &kidCount, NULL, NULL) == MP4NotFoundErr);
  MP4DisposeHandle(kidsH);
  MP4DisposeHandle(dataH);
  MP4DisposeMovie(moov);
  std::remove(path.c_str());
}
