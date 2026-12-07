/**
 * @file test_cenc_fragment_merge_saio.cpp
 * @brief When fragments are merged on open, the saio offsets that point into the fragments' senc
 *        boxes are not mdat offsets: the merged saio must be flagged so that moving the mdats (one
 *        pass over all samples per fragment) skips it.
 */
#include "test_cenc_helpers.h"

using namespace cencit;

TEST_CASE("merged saio of fragments pointing into senc is not touched by mdat moves",
          "[cenc][sai][cenc-sai]")
{
  const std::string path = "test_cenc_fragment_merge_saio.mp4";
  const ISOCencKeyInfo k = ivKey(0x31, 8, 0x01);
  {
    Writer w;
    MP4Handle entryH = w.addEntry("cenc", k, 0, 0);
    REQUIRE(ISOSetTrackFragmentDefaults(w.trak, 40, 8, 1, 0) == MP4NoErr);
    REQUIRE(MP4BeginMediaEdits(w.media) == MP4NoErr);
    REQUIRE(MP4AddMediaSamples(w.media, NULL, 0, NULL, NULL, entryH, NULL, NULL) == MP4NoErr);
    REQUIRE(MP4EndMediaEdits(w.media) == MP4NoErr);
    for(int f = 0; f < 5; f++)
    {
      w.startFragment(1);
      for(int s = 0; s < 3; s++)
      {
        std::vector<ISOCencKeyInfo> keys(1, k);
        keys[0].IV[0] = (u8)(f * 3 + s);
        std::vector<ISOCencSubsample> subs(1, sub(1, 2, 16));
        addSample(w.media, NULL, 18, infoOf(keys, subs));
      }
    }
    REQUIRE(MP4WriteMovieToFile(w.moov, path.c_str()) == MP4NoErr);
  }
  Reader r(path);
  MP4MediaAtomPtr mdia = (MP4MediaAtomPtr)r.media;
  MP4MediaInformationAtomPtr minf =
    (MP4MediaInformationAtomPtr)(mdia->true_minf ? mdia->true_minf : mdia->information);
  MP4SampleTableAtomPtr stbl = (MP4SampleTableAtomPtr)minf->sampleTable;
  REQUIRE(stbl->SampleAuxiliaryInformationOffsets->entryCount == 1);
  MP4SampleAuxiliaryInformationOffsetsAtomPtr saio;
  REQUIRE(MP4GetListEntry(stbl->SampleAuxiliaryInformationOffsets, 0, (char **)&saio) == MP4NoErr);
  CHECK(saio->entry_count == 15);
  CHECK(saio->offsetsInSenc == 1);
  /* and the SAI of every sample is still found */
  for(u32 i = 0; i < 15; i++)
  {
    ISOCencSampleInfo got;
    REQUIRE(ISOGetSampleEncryption(r.media, i + 1, &got) == MP4NoErr);
    REQUIRE(got.keyCount == 1);
    CHECK(got.keys[0].IV[0] == (u8)i);
    REQUIRE(got.subsampleCount == 1);
    CHECK(got.subsamples[0].protectedBytes == 16);
    ISOFreeCencSampleInfo(&got);
  }
  std::remove(path.c_str());
}
