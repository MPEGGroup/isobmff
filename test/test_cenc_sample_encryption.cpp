/**
 * @file test_cenc_sample_encryption.cpp
 * @brief Writing and reading per-sample encryption metadata: senc, saiz, saio and seig.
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

typedef std::vector<u8> Bytes;

Bytes readFile(const std::string &path)
{
  std::ifstream f(path, std::ios::binary);
  return Bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

u32 be32(const Bytes &b, size_t o)
{
  return ((u32)b[o] << 24) | ((u32)b[o + 1] << 16) | ((u32)b[o + 2] << 8) | b[o + 3];
}

/* Offset of the first box of the given type at or after `from`, or npos. */
size_t findBox(const Bytes &b, const char *type, size_t from = 0)
{
  for(size_t i = from + 4; i + 4 <= b.size(); i++)
    if(std::memcmp(&b[i], type, 4) == 0) return i - 4;
  return (size_t)-1;
}

ISOCencKeyInfo constKey(u8 kid)
{
  ISOCencKeyInfo k;
  std::memset(&k, 0, sizeof(k));
  std::memset(k.KID, kid, 16);
  k.constantIVSize = 16;
  std::memset(k.constantIV, 0xC0 + kid, 16);
  return k;
}

ISOCencKeyInfo ivKey(u8 kid, u32 ivSize, u8 ivFill)
{
  ISOCencKeyInfo k;
  std::memset(&k, 0, sizeof(k));
  std::memset(k.KID, kid, 16);
  k.perSampleIVSize = ivSize;
  std::memset(k.IV, ivFill, ivSize);
  return k;
}

ISOCencTrackDefaults defaultsFor(const ISOCencKeyInfo &k)
{
  ISOCencTrackDefaults d;
  std::memset(&d, 0, sizeof(d));
  d.isProtected     = 1;
  d.perSampleIVSize = k.perSampleIVSize;
  d.cryptByteBlock  = 1;
  d.skipByteBlock   = 9;
  std::memcpy(d.KID, k.KID, 16);
  d.constantIVSize = k.constantIVSize;
  std::memcpy(d.constantIV, k.constantIV, 16);
  return d;
}

struct Sample
{
  ISOCencSampleInfo info;
  std::vector<ISOCencKeyInfo> keys;
  std::vector<ISOCencSubsample> subs;
  Bytes payload;

  Sample(bool prot, const std::vector<ISOCencKeyInfo> &k, const std::vector<ISOCencSubsample> &s,
         size_t size = 8)
    : keys(k)
    , subs(s)
    , payload(size, 0x77)
  {
    std::memset(&info, 0, sizeof(info));
    info.isProtected    = prot;
    info.keyCount       = (u32)keys.size();
    info.keys           = keys.empty() ? NULL : &keys[0];
    info.subsampleCount = (u32)subs.size();
    info.subsamples     = subs.empty() ? NULL : &subs[0];
  }
  Sample(const Sample &o)
    : keys(o.keys)
    , subs(o.subs)
    , payload(o.payload)
  {
    info            = o.info;
    info.keys       = keys.empty() ? NULL : &keys[0];
    info.subsamples = subs.empty() ? NULL : &subs[0];
  }
};

ISOCencSubsample sub(u32 key, u32 clear, u32 prot)
{
  ISOCencSubsample s;
  s.keyIndex       = key;
  s.clearBytes     = clear;
  s.protectedBytes = prot;
  return s;
}

MP4Handle u32Handle(u32 v)
{
  MP4Handle h = NULL;
  MP4NewHandle(4, &h);
  std::memcpy(*h, &v, 4);
  return h;
}

void addSample(MP4Media media, MP4Handle entryH, const Sample &s)
{
  MP4Handle dataH, sizeH = u32Handle((u32)s.payload.size()), durH = u32Handle(40);
  REQUIRE(MP4NewHandle((u32)s.payload.size(), &dataH) == MP4NoErr);
  std::memcpy(*dataH, s.payload.data(), s.payload.size());
  REQUIRE(MP4AddMediaSamples(media, dataH, 1, durH, sizeH, entryH, NULL, NULL) == MP4NoErr);
  REQUIRE(ISOAddSampleEncryption(media, &s.info) == MP4NoErr);
  MP4DisposeHandle(dataH);
  MP4DisposeHandle(sizeH);
  MP4DisposeHandle(durH);
}

struct Writer
{
  MP4Movie moov    = NULL;
  MP4Track trak    = NULL;
  MP4Media media   = NULL;
  MP4Handle entryH = NULL;

  Writer(const ISOCencKeyInfo &defaultKey, u32 scheme = FOURCC_CBCS)
  {
    REQUIRE(MP4NewMovie(&moov, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff) == MP4NoErr);
    REQUIRE(MP4NewMovieTrack(moov, MP4NewTrackIsVisual, &trak) == MP4NoErr);
    REQUIRE(MP4NewTrackMedia(trak, &media, MP4VisualHandlerType, 1000, NULL) == MP4NoErr);
    REQUIRE(MP4NewHandle(0, &entryH) == MP4NoErr);
    REQUIRE(ISONewGeneralSampleDescription(trak, entryH, 1, FOURCC_AV2E, NULL) == MP4NoErr);
    ISOCencTrackDefaults d = defaultsFor(defaultKey);
    REQUIRE(ISOProtectSampleEntry(entryH, MP4VisualHandlerType, scheme, 0x00010000, &d) ==
            MP4NoErr);
  }
  ~Writer()
  {
    MP4DisposeHandle(entryH);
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

void checkSame(const ISOCencSampleInfo &got, const ISOCencSampleInfo &want)
{
  REQUIRE(got.isProtected == want.isProtected);
  REQUIRE(got.keyCount == want.keyCount);
  for(u32 i = 0; i < want.keyCount; i++)
  {
    CHECK(std::memcmp(got.keys[i].KID, want.keys[i].KID, 16) == 0);
    CHECK(got.keys[i].perSampleIVSize == want.keys[i].perSampleIVSize);
    CHECK(std::memcmp(got.keys[i].IV, want.keys[i].IV, want.keys[i].perSampleIVSize) == 0);
    CHECK(got.keys[i].constantIVSize == want.keys[i].constantIVSize);
    CHECK(std::memcmp(got.keys[i].constantIV, want.keys[i].constantIV,
                      want.keys[i].constantIVSize) == 0);
  }
  REQUIRE(got.subsampleCount == want.subsampleCount);
  for(u32 i = 0; i < want.subsampleCount; i++)
  {
    CHECK(got.subsamples[i].clearBytes == want.subsamples[i].clearBytes);
    CHECK(got.subsamples[i].protectedBytes == want.subsamples[i].protectedBytes);
    if(want.subsamples[i].protectedBytes)
      CHECK(got.subsamples[i].keyIndex == want.subsamples[i].keyIndex);
  }
}

void checkRoundTrip(const std::string &path, const std::vector<Sample> &samples)
{
  Reader r(path);
  for(size_t i = 0; i < samples.size(); i++)
  {
    CAPTURE(i + 1);
    ISOCencSampleInfo got;
    REQUIRE(ISOGetSampleEncryption(r.media, (u32)i + 1, &got) == MP4NoErr);
    checkSame(got, samples[i].info);
    ISOFreeCencSampleInfo(&got);
  }
}

/* The saio offset must land on the first byte of the senc entries. */
void checkSaioPointsAtSenc(const Bytes &file, size_t saio, size_t senc, u64 base, u64 bufBase = 0)
{
  /* saio: size type v/f [type param if flags&1] entry_count offset */
  const bool typed = (file[saio + 11] & 1) != 0;
  size_t at        = saio + 12 + (typed ? 8 : 0);
  REQUIRE(be32(file, at) == 1);
  at += 4;
  u64 off;
  if(file[saio + 8] == 0) off = be32(file, at);
  else
    off = ((u64)be32(file, at) << 32) | be32(file, at + 4);
  CHECK(base + off == bufBase + senc + 16); /* header 12 + sample_count 4 */
}
} // namespace

TEST_CASE("flat file: single key, constant IV, subsamples", "[cenc][sai]")
{
  const std::string path = "test_cenc_sai_flat.mp4";
  ISOCencKeyInfo key     = constKey(0x11);
  std::vector<Sample> samples;
  samples.push_back(Sample(true, {key}, {sub(1, 5, 100), sub(1, 7, 0x20)}));
  samples.push_back(Sample(true, {key}, {sub(1, 3, 40)}));
  samples.push_back(Sample(true, {key}, {sub(1, 9, 64), sub(1, 1, 16), sub(1, 2, 32)}));
  {
    Writer w(key);
    REQUIRE(MP4BeginMediaEdits(w.media) == MP4NoErr);
    for(size_t i = 0; i < samples.size(); i++)
      addSample(w.media, w.entryH, samples[i]);
    REQUIRE(MP4EndMediaEdits(w.media) == MP4NoErr);
    REQUIRE(MP4WriteMovieToFile(w.moov, path.c_str()) == MP4NoErr);
  }
  const Bytes file = readFile(path);

  /* v0 senc with subsamples, no IV bytes (constant IV), 3 entries */
  const size_t senc = findBox(file, "senc");
  REQUIRE(senc != (size_t)-1);
  const Bytes expectedSenc = {0,   0,    0,   12 + 4 + (2 + 12) + (2 + 6) + (2 + 18),
                              's', 'e',  'n', 'c',
                              0,   0,    0,   2,
                              0,   0,    0,   3,
                              0,   2,    0,   5,
                              0,   0,    0,   100,
                              0,   7,    0,   0,
                              0,   0x20, 0,   1,
                              0,   3,    0,   0,
                              0,   40,   0,   3,
                              0,   9,    0,   0,
                              0,   64,   0,   1,
                              0,   0,    0,   16,
                              0,   2,    0,   0,
                              0,   32};
  CHECK(Bytes(file.begin() + senc, file.begin() + senc + expectedSenc.size()) == expectedSenc);

  /* saiz: default flags, sizes 14 8 20 */
  const size_t saiz = findBox(file, "saiz");
  REQUIRE(saiz != (size_t)-1);
  CHECK(file[saiz + 8] == 0);
  CHECK(file[saiz + 12] == 0); /* default_sample_info_size 0 -> table follows */
  CHECK(be32(file, saiz + 13) == 3);
  CHECK(file[saiz + 17] == 14);
  CHECK(file[saiz + 18] == 8);
  CHECK(file[saiz + 19] == 20);

  /* no seig: every sample matches tenc */
  CHECK(findBox(file, "sgpd") == (size_t)-1);

  const size_t saio = findBox(file, "saio");
  REQUIRE(saio != (size_t)-1);
  checkSaioPointsAtSenc(file, saio, senc, 0);

  checkRoundTrip(path, samples);
  std::remove(path.c_str());
}

namespace
{
void startFragment(MP4Movie moov, MP4Media media)
{
  REQUIRE(ISOStartMovieFragment(moov) == MP4NoErr);
  MP4MediaAtomPtr mdia         = (MP4MediaAtomPtr)media;
  MP4TrackFragmentAtomPtr traf = (MP4TrackFragmentAtomPtr)mdia->information;
  ((MP4TrackFragmentHeaderAtomPtr)traf->tfhd)->sample_description_index = 1;
}

void writeFragmented(const std::string &path, const ISOCencKeyInfo &defKey,
                     const std::vector<std::vector<Sample>> &fragments)
{
  Writer w(defKey);
  REQUIRE(ISOSetTrackFragmentDefaults(w.trak, 40, 8, 1, 0) == MP4NoErr);
  REQUIRE(MP4BeginMediaEdits(w.media) == MP4NoErr);
  REQUIRE(MP4AddMediaSamples(w.media, NULL, 0, NULL, NULL, w.entryH, NULL, NULL) == MP4NoErr);
  REQUIRE(MP4EndMediaEdits(w.media) == MP4NoErr);
  for(size_t f = 0; f < fragments.size(); f++)
  {
    startFragment(w.moov, w.media);
    for(size_t i = 0; i < fragments[f].size(); i++)
      addSample(w.media, NULL, fragments[f][i]);
  }
  REQUIRE(MP4WriteMovieToFile(w.moov, path.c_str()) == MP4NoErr);
}

std::vector<Sample> flatten(const std::vector<std::vector<Sample>> &fragments)
{
  std::vector<Sample> all;
  for(size_t f = 0; f < fragments.size(); f++)
    all.insert(all.end(), fragments[f].begin(), fragments[f].end());
  return all;
}

/* Every moof's saio, resolved against the moof start, must land on that moof's senc entries. */
void checkMoofSaio(const Bytes &file, size_t expectedMoofs)
{
  size_t moof = findBox(file, "moof"), seen = 0;
  while(moof != (size_t)-1)
  {
    const size_t end  = moof + be32(file, moof);
    const size_t saio = findBox(file, "saio", moof);
    const size_t senc = findBox(file, "senc", moof);
    REQUIRE(saio < end);
    REQUIRE(senc < end);
    checkSaioPointsAtSenc(file, saio, senc, moof);
    seen++;
    moof = findBox(file, "moof", end - 4);
  }
  CHECK(seen == expectedMoofs);
}
} // namespace

TEST_CASE("fragments: per-sample IV with an unprotected sample (senc v2)", "[cenc][sai]")
{
  const std::string path = "test_cenc_sai_frag_v2.mp4";
  const ISOCencKeyInfo a = ivKey(0x0A, 8, 0x01), a2 = ivKey(0x0A, 8, 0x02);
  std::vector<std::vector<Sample>> frags(2);
  frags[0].push_back(Sample(true, {a}, {sub(1, 4, 32), sub(1, 2, 16)}));
  frags[0].push_back(Sample(false, {}, {}));
  frags[0].push_back(Sample(true, {a2}, {sub(1, 6, 48)}));
  frags[1].push_back(Sample(true, {a}, {sub(1, 1, 16)}));
  frags[1].push_back(Sample(true, {a2}, {sub(1, 3, 80), sub(1, 5, 0)}));
  writeFragmented(path, a, frags);

  const Bytes file = readFile(path);
  checkMoofSaio(file, 2);

  /* fragment 1 holds an unprotected sample: version 2, entries only for protected samples */
  const size_t senc1 = findBox(file, "senc");
  REQUIRE(senc1 != (size_t)-1);
  CHECK(file[senc1 + 8] == 2);
  CHECK(be32(file, senc1 + 12) == 2); /* sample_count: protected samples only */
  /* its unprotected sample is mapped to a seig group, the others use tenc */
  const size_t sgpd = findBox(file, "sgpd");
  REQUIRE(sgpd != (size_t)-1);
  CHECK(std::memcmp(&file[sgpd + 12], "seig", 4) == 0);
  /* fragment 2 has only protected samples matching tenc: version 0, no seig */
  const size_t senc2 = findBox(file, "senc", senc1 + 8);
  REQUIRE(senc2 != (size_t)-1);
  CHECK(file[senc2 + 8] == 0);
  CHECK(findBox(file, "sgpd", senc2) == (size_t)-1);

  checkRoundTrip(path, flatten(frags));
  std::remove(path.c_str());
}

TEST_CASE("fragments: multi-key samples (senc v1) next to single-key samples", "[cenc][sai]")
{
  const std::string path = "test_cenc_sai_frag_v1.mp4";
  const ISOCencKeyInfo a = ivKey(0x0A, 8, 0x11), b = ivKey(0x0B, 8, 0x22), c = constKey(0x0C);
  std::vector<std::vector<Sample>> frags(2);
  frags[0].push_back(Sample(true, {a, b}, {sub(1, 4, 32), sub(2, 2, 64), sub(1, 0, 16)}));
  frags[0].push_back(Sample(true, {a}, {sub(1, 3, 48)}));
  frags[0].push_back(Sample(true, {b, c}, {sub(1, 1, 16), sub(2, 0, 32)}));
  frags[1].push_back(Sample(true, {a, c}, {sub(2, 8, 16)}));
  frags[1].push_back(Sample(false, {}, {}));
  writeFragmented(path, a, frags);

  const Bytes file = readFile(path);
  checkMoofSaio(file, 2);
  const size_t senc1 = findBox(file, "senc");
  REQUIRE(senc1 != (size_t)-1);
  CHECK(file[senc1 + 8] == 1);
  /* typed saiz/saio: aux_info_type_parameter 1 */
  const size_t saiz1 = findBox(file, "saiz");
  REQUIRE(saiz1 != (size_t)-1);
  CHECK((file[saiz1 + 11] & 1) == 1);
  CHECK(be32(file, saiz1 + 16) == 1);

  checkRoundTrip(path, flatten(frags));
  std::remove(path.c_str());
}

namespace
{
struct TrackW
{
  MP4Track trak    = NULL;
  MP4Media media   = NULL;
  MP4Handle entryH = NULL;
};

/* protectedKey == NULL leaves the entry clear */
void newTrack(MP4Movie moov, const ISOCencKeyInfo *protectedKey, TrackW &t)
{
  REQUIRE(MP4NewMovieTrack(moov, MP4NewTrackIsVisual, &t.trak) == MP4NoErr);
  REQUIRE(MP4NewTrackMedia(t.trak, &t.media, MP4VisualHandlerType, 1000, NULL) == MP4NoErr);
  REQUIRE(MP4NewHandle(0, &t.entryH) == MP4NoErr);
  REQUIRE(ISONewGeneralSampleDescription(t.trak, t.entryH, 1, FOURCC_AV2E, NULL) == MP4NoErr);
  if(protectedKey)
  {
    ISOCencTrackDefaults d = defaultsFor(*protectedKey);
    REQUIRE(ISOProtectSampleEntry(t.entryH, MP4VisualHandlerType, FOURCC_CBCS, 0x00010000, &d) ==
            MP4NoErr);
  }
  REQUIRE(MP4BeginMediaEdits(t.media) == MP4NoErr);
}

void addClear(MP4Media media, MP4Handle entryH, size_t size)
{
  MP4Handle dataH, sizeH = u32Handle((u32)size), durH = u32Handle(40);
  REQUIRE(MP4NewHandle((u32)size, &dataH) == MP4NoErr);
  std::memset(*dataH, 0x66, size);
  REQUIRE(MP4AddMediaSamples(media, dataH, 1, durH, sizeH, entryH, NULL, NULL) == MP4NoErr);
  MP4DisposeHandle(dataH);
  MP4DisposeHandle(sizeH);
  MP4DisposeHandle(durH);
}

void checkTrack(MP4Movie moov, u32 trackNumber, const std::vector<Sample> &samples)
{
  MP4Track trak;
  MP4Media media;
  REQUIRE(MP4GetMovieIndTrack(moov, trackNumber, &trak) == MP4NoErr);
  REQUIRE(MP4GetTrackMedia(trak, &media) == MP4NoErr);
  for(size_t i = 0; i < samples.size(); i++)
  {
    CAPTURE(trackNumber);
    CAPTURE(i + 1);
    ISOCencSampleInfo got;
    REQUIRE(ISOGetSampleEncryption(media, (u32)i + 1, &got) == MP4NoErr);
    checkSame(got, samples[i].info);
    ISOFreeCencSampleInfo(&got);
  }
}
} // namespace

TEST_CASE("flat file: two protected tracks keep their own SAI, the first track is clear",
          "[cenc][sai]")
{
  const std::string path  = "test_cenc_sai_tracks.mp4";
  const ISOCencKeyInfo k2 = ivKey(0x21, 8, 0x31), k3 = ivKey(0x31, 16, 0x41);
  std::vector<Sample> t2, t3;
  t2.push_back(Sample(true, {k2}, {sub(1, 2, 16)}));
  t2.push_back(Sample(true, {ivKey(0x21, 8, 0x32)}, {sub(1, 4, 32), sub(1, 1, 0)}));
  t3.push_back(Sample(true, {k3}, {sub(1, 9, 48)}));
  t3.push_back(Sample(true, {ivKey(0x31, 16, 0x42)}, {sub(1, 7, 96)}));
  t3.push_back(Sample(true, {ivKey(0x31, 16, 0x43)}, {sub(1, 3, 16)}));
  {
    MP4Movie moov;
    REQUIRE(MP4NewMovie(&moov, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff) == MP4NoErr);
    TrackW c, p2, p3;
    newTrack(moov, NULL, c);
    newTrack(moov, &k2, p2);
    newTrack(moov, &k3, p3);
    addClear(c.media, c.entryH, 5);
    for(size_t i = 0; i < t2.size(); i++)
      addSample(p2.media, p2.entryH, t2[i]);
    for(size_t i = 0; i < t3.size(); i++)
      addSample(p3.media, p3.entryH, t3[i]);
    REQUIRE(MP4EndMediaEdits(c.media) == MP4NoErr);
    REQUIRE(MP4EndMediaEdits(p2.media) == MP4NoErr);
    REQUIRE(MP4EndMediaEdits(p3.media) == MP4NoErr);
    REQUIRE(MP4WriteMovieToFile(moov, path.c_str()) == MP4NoErr);
    MP4DisposeHandle(c.entryH);
    MP4DisposeHandle(p2.entryH);
    MP4DisposeHandle(p3.entryH);
    MP4DisposeMovie(moov);
  }
  const Bytes file = readFile(path);
  /* each protected track has its own senc, and each saio points at its own */
  const size_t senc1 = findBox(file, "senc");
  const size_t senc2 = findBox(file, "senc", senc1 + 8);
  REQUIRE(senc1 != (size_t)-1);
  REQUIRE(senc2 != (size_t)-1);
  CHECK(findBox(file, "senc", senc2 + 8) == (size_t)-1);
  const size_t saio1 = findBox(file, "saio");
  const size_t saio2 = findBox(file, "saio", saio1 + 8);
  REQUIRE(saio2 != (size_t)-1);
  CHECK(findBox(file, "saio", saio2 + 8) == (size_t)-1);
  const size_t saiz2 = findBox(file, "saiz", findBox(file, "saiz") + 8);
  REQUIRE(saiz2 != (size_t)-1);
  CHECK(findBox(file, "saiz", saiz2 + 8) == (size_t)-1);
  checkSaioPointsAtSenc(file, saio1, senc1, 0);
  checkSaioPointsAtSenc(file, saio2, senc2, 0);

  Reader r(path);
  checkTrack(r.moov, 2, t2);
  checkTrack(r.moov, 3, t3);
  /* the clear track reports unprotected samples */
  MP4Track trak;
  MP4Media media;
  REQUIRE(MP4GetMovieIndTrack(r.moov, 1, &trak) == MP4NoErr);
  REQUIRE(MP4GetTrackMedia(trak, &media) == MP4NoErr);
  ISOCencSampleInfo got;
  REQUIRE(ISOGetSampleEncryption(media, 1, &got) == MP4NoErr);
  CHECK(got.isProtected == 0);
  std::remove(path.c_str());
}

TEST_CASE("SAI larger than 255 bytes uses saiz version 1 and the saie brand", "[cenc][sai]")
{
  const std::string path = "test_cenc_sai_big.mp4";
  const ISOCencKeyInfo k = ivKey(0x44, 8, 0x55);
  std::vector<ISOCencSubsample> subs;
  for(u32 i = 0; i < 50; i++)
    subs.push_back(sub(1, i + 1, 16 * (i + 1)));
  std::vector<Sample> samples;
  samples.push_back(Sample(true, {k}, subs));
  samples.push_back(Sample(true, {k}, {sub(1, 1, 16)}));
  {
    Writer w(k);
    REQUIRE(ISOSetMovieBrand(w.moov, ISOISOBrand, 1) == MP4NoErr);
    REQUIRE(MP4BeginMediaEdits(w.media) == MP4NoErr);
    for(size_t i = 0; i < samples.size(); i++)
      addSample(w.media, w.entryH, samples[i]);
    REQUIRE(MP4EndMediaEdits(w.media) == MP4NoErr);
    REQUIRE(MP4WriteMovieToFile(w.moov, path.c_str()) == MP4NoErr);
  }
  const Bytes file  = readFile(path);
  const size_t saiz = findBox(file, "saiz");
  REQUIRE(saiz != (size_t)-1);
  CHECK(file[saiz + 8] == 1); /* 16-bit sizes */
  const size_t ftyp = findBox(file, "ftyp");
  REQUIRE(ftyp != (size_t)-1);
  CHECK(findBox(Bytes(file.begin() + ftyp, file.begin() + ftyp + be32(file, ftyp)), "saie") !=
        (size_t)-1);
  checkRoundTrip(path, samples);
  std::remove(path.c_str());
}

TEST_CASE("constant IV without subsamples needs no SAI", "[cenc][sai]")
{
  const std::string path = "test_cenc_sai_none.mp4";
  const ISOCencKeyInfo k = constKey(0x66);
  std::vector<Sample> samples;
  samples.push_back(Sample(true, {k}, {}));
  samples.push_back(Sample(true, {k}, {}));
  {
    Writer w(k);
    REQUIRE(MP4BeginMediaEdits(w.media) == MP4NoErr);
    for(size_t i = 0; i < samples.size(); i++)
      addSample(w.media, w.entryH, samples[i]);
    REQUIRE(MP4EndMediaEdits(w.media) == MP4NoErr);
    REQUIRE(MP4WriteMovieToFile(w.moov, path.c_str()) == MP4NoErr);
  }
  const Bytes file = readFile(path);
  CHECK(findBox(file, "senc") == (size_t)-1);
  CHECK(findBox(file, "saiz") == (size_t)-1);
  CHECK(findBox(file, "saio") == (size_t)-1);
  checkRoundTrip(path, samples);
  std::remove(path.c_str());
}

TEST_CASE("saio offsets are laid out by the library and widen past 32 bits", "[cenc][sai]")
{
  const ISOCencKeyInfo k = ivKey(0x77, 8, 0x01);
  Writer w(k);
  REQUIRE(MP4BeginMediaEdits(w.media) == MP4NoErr);
  addSample(w.media, w.entryH, Sample(true, {k}, {sub(1, 2, 16)}));
  REQUIRE(MP4EndMediaEdits(w.media) == MP4NoErr);
  REQUIRE(MP4CencFinalizeMedia((MP4MediaAtomPtr)w.media) == MP4NoErr);

  MP4PrivateMovieRecordPtr movie = (MP4PrivateMovieRecordPtr)w.moov;
  MP4AtomPtr root                = movie->moovAtomPtr;
  const u64 base                 = 0xFFFFFFF0ull;
  REQUIRE(MP4CencPrepareWrite(NULL, root, base) == MP4NoErr);
  Bytes buf((size_t)root->size);
  REQUIRE(root->serialize(root, (char *)&buf[0]) == MP4NoErr);

  const size_t saio = findBox(buf, "saio");
  const size_t senc = findBox(buf, "senc");
  REQUIRE(saio != (size_t)-1);
  REQUIRE(senc != (size_t)-1);
  CHECK(buf[saio + 8] == 1); /* the offset does not fit 32 bits: version 1 */
  checkSaioPointsAtSenc(buf, saio, senc, 0, base);
}

TEST_CASE("ISOAddSampleEncryption and the write step reject inconsistent input", "[cenc][sai]")
{
  const ISOCencKeyInfo k = ivKey(0x88, 8, 0x01);
  ISOCencSampleInfo bad;
  ISOCencKeyInfo keys[1]   = {k};
  ISOCencSubsample subs[1] = {sub(1, 2, 16)};

  SECTION("an unprotected sample entry")
  {
    MP4Movie moov;
    TrackW t;
    REQUIRE(MP4NewMovie(&moov, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff) == MP4NoErr);
    newTrack(moov, NULL, t);
    addClear(t.media, t.entryH, 4);
    std::memset(&bad, 0, sizeof(bad));
    CHECK(ISOAddSampleEncryption(t.media, &bad) == MP4BadParamErr);
    MP4DisposeHandle(t.entryH);
    MP4DisposeMovie(moov);
  }

  SECTION("malformed infos")
  {
    Writer w(k);
    REQUIRE(MP4BeginMediaEdits(w.media) == MP4NoErr);
    addClear(w.media, w.entryH, 4);
    std::memset(&bad, 0, sizeof(bad));
    bad.isProtected = 1; /* protected without keys */
    CHECK(ISOAddSampleEncryption(w.media, &bad) == MP4BadParamErr);
    bad.keyCount       = 1;
    bad.keys           = keys;
    bad.subsampleCount = 1;
    bad.subsamples     = subs;
    subs[0].keyIndex   = 2; /* beyond keyCount */
    CHECK(ISOAddSampleEncryption(w.media, &bad) == MP4BadParamErr);
    subs[0].keyIndex   = 1;
    subs[0].clearBytes = 0x10000;
    CHECK(ISOAddSampleEncryption(w.media, &bad) == MP4BadParamErr);
    subs[0].clearBytes      = 2;
    keys[0].perSampleIVSize = 4;
    CHECK(ISOAddSampleEncryption(w.media, &bad) == MP4BadParamErr);
    keys[0].perSampleIVSize = 0; /* constant IV needs 8 or 16 bytes */
    keys[0].constantIVSize  = 12;
    CHECK(ISOAddSampleEncryption(w.media, &bad) == MP4BadParamErr);
    bad.isProtected = 0; /* unprotected with keys */
    CHECK(ISOAddSampleEncryption(w.media, &bad) == MP4BadParamErr);
  }

  SECTION("fewer records than samples")
  {
    Writer w(k);
    REQUIRE(MP4BeginMediaEdits(w.media) == MP4NoErr);
    addSample(w.media, w.entryH, Sample(true, {k}, {sub(1, 2, 16)}));
    addClear(w.media, w.entryH, 4); /* no record for this sample */
    REQUIRE(MP4EndMediaEdits(w.media) == MP4NoErr);
    CHECK(MP4WriteMovieToFile(w.moov, "test_cenc_sai_bad.mp4") == MP4BadDataErr);
    std::remove("test_cenc_sai_bad.mp4");
  }

  SECTION("keys of different IV sizes in one track")
  {
    const ISOCencKeyInfo k8 = ivKey(0x01, 8, 1), k16 = ivKey(0x02, 16, 2);
    Writer w(k8);
    REQUIRE(MP4BeginMediaEdits(w.media) == MP4NoErr);
    addSample(w.media, w.entryH, Sample(true, {k8, k16}, {sub(1, 2, 16), sub(2, 1, 16)}));
    REQUIRE(MP4EndMediaEdits(w.media) == MP4NoErr);
    CHECK(MP4WriteMovieToFile(w.moov, "test_cenc_sai_bad.mp4") == MP4NotImplementedErr);
    std::remove("test_cenc_sai_bad.mp4");
  }
}

TEST_CASE("fragments: a multi-key fragment followed by a single-key fragment", "[cenc][sai]")
{
  const std::string path = "test_cenc_sai_mixed_layouts.mp4";
  const ISOCencKeyInfo a = ivKey(0x0A, 8, 0x11), b = ivKey(0x0B, 8, 0x22);
  std::vector<std::vector<Sample>> frags(3);
  frags[0].push_back(Sample(true, {a, b}, {sub(1, 4, 32), sub(2, 2, 64)}));
  frags[1].push_back(Sample(true, {a}, {sub(1, 3, 48)})); /* version 0, parameter 0 */
  frags[1].push_back(Sample(true, {ivKey(0x0A, 8, 0x12)}, {sub(1, 1, 16)}));
  frags[2].push_back(Sample(true, {a, b}, {sub(2, 4, 32)})); /* back to multi-key */
  writeFragmented(path, a, frags);
  checkRoundTrip(path, flatten(frags));
  std::remove(path.c_str());
}

TEST_CASE("flat protected write does not leak saiz/saio", "[cenc][leakreg]")
{
  const std::string path = "test_cenc_leak_flat.mp4";
  ISOCencKeyInfo key     = constKey(0x11);
  Sample s(true, {key}, {sub(1, 5, 100), sub(1, 7, 32)});
  Writer w(key);
  REQUIRE(MP4BeginMediaEdits(w.media) == MP4NoErr);
  for(int i = 0; i < 3; i++)
    addSample(w.media, w.entryH, s);
  REQUIRE(MP4EndMediaEdits(w.media) == MP4NoErr);
  REQUIRE(MP4WriteMovieToFile(w.moov, path.c_str()) == MP4NoErr);
}

TEST_CASE("fragmented protected write does not leak traf saiz/saio or trex", "[cenc][leakreg]")
{
  ISOCencKeyInfo key = constKey(0x22);
  std::vector<std::vector<Sample>> frags(2);
  for(int f = 0; f < 2; f++)
    for(int i = 0; i < 2; i++)
      frags[f].push_back(Sample(true, {key}, {sub(1, 5, 100), sub(1, 7, 32)}));
  writeFragmented("test_cenc_leak_frag.mp4", key, frags);
  std::remove("test_cenc_leak_frag.mp4");
}

TEST_CASE("multi-key track: single-key samples use multi-key seig entries too", "[cenc][sai]")
{
  /* In a multi-key (version 1) senc every sample is parsed with the multi-key layout, so the
     'seig' entry of a single-key sample must be a multi-key entry (multi_key_flag 1, one key) as
     well, or a reader that selects the SAI layout from the entry (GPAC) loses sync. */
  const std::string path = "test_cenc_sai_mk_flag.mp4";
  const ISOCencKeyInfo a = ivKey(0x0A, 8, 0x11), b = ivKey(0x0B, 8, 0x22);
  std::vector<std::vector<Sample>> frags(1);
  frags[0].push_back(Sample(true, {a, b}, {sub(1, 4, 32), sub(2, 2, 64)}));
  frags[0].push_back(Sample(true, {a}, {sub(1, 3, 48)}));
  frags[0].push_back(Sample(true, {b}, {sub(1, 3, 48)}));
  writeFragmented(path, a, frags);

  const Bytes file  = readFile(path);
  const size_t sgpd = findBox(file, "sgpd");
  REQUIRE(sgpd != (size_t)-1);
  REQUIRE(file[sgpd + 8] == 1); /* version 1, entries carry their length */
  const u32 defaultLength = be32(file, sgpd + 16);
  REQUIRE(defaultLength == 0);
  const u32 entries = be32(file, sgpd + 20);
  CHECK(entries == 3);
  size_t at = sgpd + 24;
  for(u32 i = 0; i < entries; i++)
  {
    const u32 len = be32(file, at);
    at += 4;
    CHECK((file[at] & 0x80) == 0x80); /* multi_key_flag */
    CHECK(file[at + 2] == 1);         /* isProtected */
    at += len;
  }
  checkRoundTrip(path, flatten(frags));
  std::remove(path.c_str());
}

TEST_CASE("flat file: the senc is a child of the trak, saiz and saio stay in the stbl",
          "[cenc][sai]")
{
  /* ISO/IEC 23001-7: the senc is a child of the TrackBox or the TrackFragmentBox */
  const std::string path = "test_cenc_senc_in_trak.mp4";
  ISOCencKeyInfo key     = constKey(0x33);
  Sample s(true, {key}, {sub(1, 5, 100), sub(1, 7, 32)});
  {
    Writer w(key);
    REQUIRE(MP4BeginMediaEdits(w.media) == MP4NoErr);
    for(int i = 0; i < 3; i++)
      addSample(w.media, w.entryH, s);
    REQUIRE(MP4EndMediaEdits(w.media) == MP4NoErr);
    REQUIRE(MP4WriteMovieToFile(w.moov, path.c_str()) == MP4NoErr);
  }
  const Bytes file  = readFile(path);
  const size_t trak = findBox(file, "trak"), stbl = findBox(file, "stbl");
  const size_t senc = findBox(file, "senc");
  REQUIRE(trak != (size_t)-1);
  REQUIRE(stbl != (size_t)-1);
  REQUIRE(senc != (size_t)-1);
  const size_t trakEnd = trak + be32(file, trak), stblEnd = stbl + be32(file, stbl);
  CHECK((senc > trak && senc + be32(file, senc) <= trakEnd));
  CHECK(!(senc > stbl && senc < stblEnd));
  for(const char *t : {"saiz", "saio"})
  {
    const size_t at = findBox(file, t);
    REQUIRE(at != (size_t)-1);
    CHECK((at > stbl && at < stblEnd));
  }
  checkRoundTrip(path, std::vector<Sample>(3, s));
  std::remove(path.c_str());
}
