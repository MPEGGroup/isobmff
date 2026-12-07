/**
 * @file test_stsz_size_table.cpp
 * @brief Fragmented read: sample sizes survive the switch from constant sizes to a size table.
 *
 * A parsed 'stsz' with sample_size 0 owns an (empty) size table. When the first merged fragment
 * had only samples of the default size and a later one had other sizes, the samples of the first
 * fragment kept the 0 they were calloc'ed with (seen with GPAC output: one single-sample 'traf'
 * with a 'tfhd' default size, then a 'traf' with explicit sizes).
 */

#include <catch.hpp>
#include <ISOMovies.h>
extern "C"
{
#include <MP4Atoms.h>
}
#include <cstdio>
#include <cstring>
#include <vector>

namespace
{
MP4Handle u32h(u32 v)
{
  MP4Handle h = NULL;
  MP4NewHandle(4, &h);
  std::memcpy(*h, &v, 4);
  return h;
}

void addClearSample(MP4Media media, MP4Handle entryH, u32 size)
{
  MP4Handle dataH, sizeH = u32h(size), durH = u32h(40);
  REQUIRE(MP4NewHandle(size, &dataH) == MP4NoErr);
  std::memset(*dataH, 0x55, size);
  REQUIRE(MP4AddMediaSamples(media, dataH, 1, durH, sizeH, entryH, NULL, NULL) == MP4NoErr);
  MP4DisposeHandle(dataH);
  MP4DisposeHandle(sizeH);
  MP4DisposeHandle(durH);
}
} // namespace

TEST_CASE("fragments: sample sizes survive a uniform first fragment followed by varying sizes",
          "[stsz][fragments]")
{
  const char *path = "test_stsz_uniform_first_run.mp4";
  {
    MP4Movie moov = NULL;
    MP4Track trak = NULL;
    MP4Media media = NULL;
    MP4Handle entryH = NULL;
    REQUIRE(MP4NewMovie(&moov, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff) == MP4NoErr);
    REQUIRE(MP4NewMovieTrack(moov, MP4NewTrackIsVisual, &trak) == MP4NoErr);
    REQUIRE(MP4NewTrackMedia(trak, &media, MP4VisualHandlerType, 1000, NULL) == MP4NoErr);
    REQUIRE(MP4NewHandle(0, &entryH) == MP4NoErr);
    REQUIRE(ISONewGeneralSampleDescription(trak, entryH, 1, MP4_FOUR_CHAR_CODE('a', 'v', '2', 'E'),
                                           NULL) == MP4NoErr);
    REQUIRE(ISOSetTrackFragmentDefaults(trak, 40, 8, 1, 0) == MP4NoErr);
    REQUIRE(MP4BeginMediaEdits(media) == MP4NoErr);
    REQUIRE(MP4AddMediaSamples(media, NULL, 0, NULL, NULL, entryH, NULL, NULL) == MP4NoErr);
    REQUIRE(MP4EndMediaEdits(media) == MP4NoErr);
    const u32 sizes[2][2] = {{8, 0}, {12, 20}}; /* fragment 1: one sample of the default size */
    for(int f = 0; f < 2; f++)
    {
      REQUIRE(ISOStartMovieFragment(moov) == MP4NoErr);
      MP4TrackFragmentAtomPtr traf = (MP4TrackFragmentAtomPtr)((MP4MediaAtomPtr)media)->information;
      ((MP4TrackFragmentHeaderAtomPtr)traf->tfhd)->sample_description_index = 1;
      for(int i = 0; i < 2 && sizes[f][i]; i++)
        addClearSample(media, NULL, sizes[f][i]);
    }
    REQUIRE(MP4WriteMovieToFile(moov, path) == MP4NoErr);
    MP4DisposeHandle(entryH);
    MP4DisposeMovie(moov);
  }
  MP4Movie moov = NULL;
  MP4Track trak;
  MP4Media media;
  REQUIRE(MP4OpenMovieFile(&moov, path, MP4OpenMovieNormal) == MP4NoErr);
  REQUIRE(MP4GetMovieIndTrack(moov, 1, &trak) == MP4NoErr);
  REQUIRE(MP4GetTrackMedia(trak, &media) == MP4NoErr);
  const u32 want[3] = {8, 12, 20};
  for(u32 i = 0; i < 3; i++)
  {
    CAPTURE(i + 1);
    MP4Handle s = NULL;
    u32 size = 0, flags, sdi;
    u64 dts, dur;
    s32 cto;
    REQUIRE(MP4NewHandle(0, &s) == MP4NoErr);
    REQUIRE(MP4GetIndMediaSample(media, i + 1, s, &size, &dts, &cto, &dur, &flags, &sdi) == MP4NoErr);
    CHECK(size == want[i]);
    MP4DisposeHandle(s);
  }
  MP4DisposeMovie(moov);
  std::remove(path);
}

TEST_CASE("fragments: first sample added one at a time reads back with its own size",
          "[stsz][fragments]")
{
  const char *path = "test_stsz_one_per_call.mp4";
  const u32 sizes[3] = {100, 50, 60};
  {
    MP4Movie moov = NULL;
    MP4Track trak = NULL;
    MP4Media media = NULL;
    MP4Handle entryH = NULL;
    REQUIRE(MP4NewMovie(&moov, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff) == MP4NoErr);
    REQUIRE(MP4NewMovieTrack(moov, MP4NewTrackIsVisual, &trak) == MP4NoErr);
    REQUIRE(MP4NewTrackMedia(trak, &media, MP4VisualHandlerType, 1000, NULL) == MP4NoErr);
    REQUIRE(MP4NewHandle(0, &entryH) == MP4NoErr);
    REQUIRE(ISONewGeneralSampleDescription(trak, entryH, 1, MP4_FOUR_CHAR_CODE('t', 's', 't', '1'),
                                           NULL) == MP4NoErr);
    REQUIRE(ISOSetTrackFragmentDefaults(trak, 40, 8, 1, 0) == MP4NoErr);
    REQUIRE(MP4BeginMediaEdits(media) == MP4NoErr);
    REQUIRE(MP4AddMediaSamples(media, NULL, 0, NULL, NULL, entryH, NULL, NULL) == MP4NoErr);
    REQUIRE(MP4EndMediaEdits(media) == MP4NoErr);
    REQUIRE(ISOStartMovieFragment(moov) == MP4NoErr);
    MP4TrackFragmentAtomPtr traf = (MP4TrackFragmentAtomPtr)((MP4MediaAtomPtr)media)->information;
    ((MP4TrackFragmentHeaderAtomPtr)traf->tfhd)->sample_description_index = 1;
    for(int i = 0; i < 3; i++)
      addClearSample(media, NULL, sizes[i]);
    REQUIRE(MP4WriteMovieToFile(moov, path) == MP4NoErr);
    MP4DisposeHandle(entryH);
    MP4DisposeMovie(moov);
  }
  MP4Movie moov = NULL;
  MP4Track trak;
  MP4Media media;
  REQUIRE(MP4OpenMovieFile(&moov, path, MP4OpenMovieNormal) == MP4NoErr);
  REQUIRE(MP4GetMovieIndTrack(moov, 1, &trak) == MP4NoErr);
  REQUIRE(MP4GetTrackMedia(trak, &media) == MP4NoErr);
  for(u32 i = 0; i < 3; i++)
  {
    CAPTURE(i + 1);
    MP4Handle s = NULL;
    u32 size = 0, flags, sdi;
    u64 dts, dur;
    s32 cto;
    REQUIRE(MP4NewHandle(0, &s) == MP4NoErr);
    REQUIRE(MP4GetIndMediaSample(media, i + 1, s, &size, &dts, &cto, &dur, &flags, &sdi) == MP4NoErr);
    CHECK(size == sizes[i]);
    MP4DisposeHandle(s);
  }
  MP4DisposeMovie(moov);
  std::remove(path);
}
