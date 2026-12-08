/**
 * @file test_cenc_atoms.cpp
 * @brief CENC atoms: tenc, pssh, senc, saiz, saio and the seig group entry.
 */

#include <catch.hpp>

#include <cstdint>
#include <vector>

// MP4LinkedList.h has no extern "C" guards.
extern "C"
{
#include "ISOMovies.h"
#include "MP4Atoms.h"
}

namespace
{

// Serializes an atom and returns its bytes; the atom is left alive for the caller.
std::vector<uint8_t> serialize_atom(MP4AtomPtr atom)
{
  CHECK((atom->calculateSize(atom)) == (MP4NoErr));
  std::vector<uint8_t> buf(atom->size);
  CHECK((atom->serialize(atom, reinterpret_cast<char *>(buf.data()))) == (MP4NoErr));
  return buf;
}

MP4AtomPtr parse_atom(const std::vector<uint8_t> &bytes)
{
  MP4Handle h = nullptr;
  CHECK((MP4NewHandle(static_cast<u32>(bytes.size()), &h)) == (MP4NoErr));
  std::copy(bytes.begin(), bytes.end(), reinterpret_cast<uint8_t *>(*h));
  MP4AtomPtr atom = nullptr;
  CHECK((MP4ParseAtomFromHandle(h, &atom)) == (MP4NoErr));
  MP4DisposeHandle(h);
  return atom;
}

} // namespace

// Harness check on an existing atom: proves the serialize/parse helpers work before new atoms land.
TEST_CASE("CencAtomsHarness.SchmRoundTrip", "[cenc]")
{
  MP4AtomPtr atom = nullptr;
  REQUIRE((MP4CreateAtom(MP4SchemeTypeAtomType, &atom)) == (MP4NoErr));
  auto *schm           = reinterpret_cast<MP4SchemeTypeAtomPtr>(atom);
  schm->scheme_type    = MP4_FOUR_CHAR_CODE('c', 'b', 'c', 's');
  schm->scheme_version = 0x00010000;

  const std::vector<uint8_t> bytes    = serialize_atom(atom);
  const std::vector<uint8_t> expected = {0, 0, 0,   20,  's', 'c', 'h', 'm', 0, 0,
                                         0, 0, 'c', 'b', 'c', 's', 0,   1,   0, 0};
  CHECK((bytes) == (expected));

  MP4AtomPtr parsed = parse_atom(bytes);
  REQUIRE((parsed) != (nullptr));
  auto *out = reinterpret_cast<MP4SchemeTypeAtomPtr>(parsed);
  CHECK((out->scheme_type) == (schm->scheme_type));
  CHECK((out->scheme_version) == (schm->scheme_version));

  atom->destroy(atom);
  parsed->destroy(parsed);
}

namespace
{

constexpr uint8_t kKid[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
constexpr uint8_t kIv[16]  = {0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7,
                              0xA8, 0xA9, 0xAA, 0xAB, 0xAC, 0xAD, 0xAE, 0xAF};

MP4TrackEncryptionAtomPtr new_tenc(uint32_t version)
{
  MP4AtomPtr atom = nullptr;
  CHECK((MP4CreateAtom(MP4TrackEncryptionAtomType, &atom)) == (MP4NoErr));
  auto *tenc    = reinterpret_cast<MP4TrackEncryptionAtomPtr>(atom);
  tenc->version = version;
  std::copy(kKid, kKid + 16, tenc->default_KID);
  return tenc;
}

std::vector<uint8_t> tenc_header(uint32_t size, uint8_t version)
{
  return {0,
          0,
          static_cast<uint8_t>(size >> 8),
          static_cast<uint8_t>(size),
          't',
          'e',
          'n',
          'c',
          version,
          0,
          0,
          0};
}

} // namespace

TEST_CASE("CencAtomsTenc.CbcsConstantIv", "[cenc]")
{
  auto *tenc                       = new_tenc(1);
  tenc->default_crypt_byte_block   = 1;
  tenc->default_skip_byte_block    = 9;
  tenc->default_isProtected        = 1;
  tenc->default_Per_Sample_IV_Size = 0;
  tenc->default_constant_IV_size   = 16;
  std::copy(kIv, kIv + 16, tenc->default_constant_IV);

  std::vector<uint8_t> expected = tenc_header(49, 1);
  expected.insert(expected.end(), {0x00, 0x19, 0x01, 0x00});
  expected.insert(expected.end(), kKid, kKid + 16);
  expected.push_back(16);
  expected.insert(expected.end(), kIv, kIv + 16);

  const auto bytes = serialize_atom(reinterpret_cast<MP4AtomPtr>(tenc));
  CHECK((bytes) == (expected));

  auto *out = reinterpret_cast<MP4TrackEncryptionAtomPtr>(parse_atom(bytes));
  REQUIRE((out) != (nullptr));
  CHECK((out->version) == (1u));
  CHECK((out->default_crypt_byte_block) == (1u));
  CHECK((out->default_skip_byte_block) == (9u));
  CHECK((out->default_isProtected) == (1u));
  CHECK((out->default_Per_Sample_IV_Size) == (0u));
  CHECK((out->default_constant_IV_size) == (16u));
  CHECK(std::equal(kKid, kKid + 16, out->default_KID));
  CHECK(std::equal(kIv, kIv + 16, out->default_constant_IV));

  tenc->destroy(reinterpret_cast<MP4AtomPtr>(tenc));
  out->destroy(reinterpret_cast<MP4AtomPtr>(out));
}

TEST_CASE("CencAtomsTenc.Version0PerSampleIv", "[cenc]")
{
  auto *tenc                       = new_tenc(0);
  tenc->default_isProtected        = 1;
  tenc->default_Per_Sample_IV_Size = 8;

  std::vector<uint8_t> expected = tenc_header(32, 0);
  expected.insert(expected.end(), {0x00, 0x00, 0x01, 0x08});
  expected.insert(expected.end(), kKid, kKid + 16);

  const auto bytes = serialize_atom(reinterpret_cast<MP4AtomPtr>(tenc));
  CHECK((bytes) == (expected));

  auto *out = reinterpret_cast<MP4TrackEncryptionAtomPtr>(parse_atom(bytes));
  REQUIRE((out) != (nullptr));
  CHECK((out->default_Per_Sample_IV_Size) == (8u));
  CHECK((out->default_constant_IV_size) == (0u));

  tenc->destroy(reinterpret_cast<MP4AtomPtr>(tenc));
  out->destroy(reinterpret_cast<MP4AtomPtr>(out));
}

TEST_CASE("CencAtomsTenc.UnprotectedHasNoConstantIv", "[cenc]")
{
  auto *tenc                = new_tenc(1);
  tenc->default_isProtected = 0;
  const auto bytes          = serialize_atom(reinterpret_cast<MP4AtomPtr>(tenc));
  CHECK((bytes.size()) == (32u));
  tenc->destroy(reinterpret_cast<MP4AtomPtr>(tenc));
}

TEST_CASE("CencAtomsTenc.SerializeRejectsInvalidFields", "[cenc]")
{
  auto *v0_pattern                     = new_tenc(0);
  v0_pattern->default_crypt_byte_block = 1;
  MP4AtomPtr a                         = reinterpret_cast<MP4AtomPtr>(v0_pattern);
  REQUIRE((a->calculateSize(a)) == (MP4NoErr));
  std::vector<uint8_t> buf(a->size);
  CHECK((a->serialize(a, reinterpret_cast<char *>(buf.data()))) != (MP4NoErr));
  a->destroy(a);

  auto *bad_iv                       = new_tenc(1);
  bad_iv->default_isProtected        = 1;
  bad_iv->default_Per_Sample_IV_Size = 4;
  a                                  = reinterpret_cast<MP4AtomPtr>(bad_iv);
  REQUIRE((a->calculateSize(a)) == (MP4NoErr));
  buf.assign(a->size, 0);
  CHECK((a->serialize(a, reinterpret_cast<char *>(buf.data()))) != (MP4NoErr));
  a->destroy(a);
}

TEST_CASE("CencAtomsTenc.ParseRejectsMalformed", "[cenc]")
{
  MP4AtomPtr out = nullptr;
  auto parse     = [&](const std::vector<uint8_t> &bytes)
  {
    MP4Handle h = nullptr;
    CHECK((MP4NewHandle(static_cast<u32>(bytes.size()), &h)) == (MP4NoErr));
    std::copy(bytes.begin(), bytes.end(), reinterpret_cast<uint8_t *>(*h));
    MP4Err err = MP4ParseAtomFromHandle(h, &out);
    MP4DisposeHandle(h);
    return err;
  };

  // Version 0 with a non-zero second reserved byte.
  std::vector<uint8_t> v0_pattern = tenc_header(32, 0);
  v0_pattern.insert(v0_pattern.end(), {0x00, 0x19, 0x01, 0x08});
  v0_pattern.insert(v0_pattern.end(), kKid, kKid + 16);
  CHECK((parse(v0_pattern)) != (MP4NoErr));

  // Per_Sample_IV_Size of 4.
  std::vector<uint8_t> bad_iv = tenc_header(32, 1);
  bad_iv.insert(bad_iv.end(), {0x00, 0x19, 0x01, 0x04});
  bad_iv.insert(bad_iv.end(), kKid, kKid + 16);
  CHECK((parse(bad_iv)) != (MP4NoErr));

  // Constant IV size of 12 (only 8 and 16 are defined).
  std::vector<uint8_t> odd_const = tenc_header(45, 1);
  odd_const.insert(odd_const.end(), {0x00, 0x19, 0x01, 0x00});
  odd_const.insert(odd_const.end(), kKid, kKid + 16);
  odd_const.push_back(12);
  odd_const.insert(odd_const.end(), 12, 0xAA);
  CHECK((parse(odd_const)) != (MP4NoErr));

  // Constant IV size of 17.
  std::vector<uint8_t> big_const = tenc_header(50, 1);
  big_const.insert(big_const.end(), {0x00, 0x19, 0x01, 0x00});
  big_const.insert(big_const.end(), kKid, kKid + 16);
  big_const.push_back(17);
  big_const.insert(big_const.end(), 17, 0xEE);
  CHECK((parse(big_const)) != (MP4NoErr));

  // Constant IV declared but truncated.
  std::vector<uint8_t> truncated = tenc_header(40, 1);
  truncated.insert(truncated.end(), {0x00, 0x19, 0x01, 0x00});
  truncated.insert(truncated.end(), kKid, kKid + 16);
  truncated.push_back(16);
  truncated.insert(truncated.end(), 8, 0xEE);
  CHECK((parse(truncated)) != (MP4NoErr));
}

TEST_CASE("CencAtomsTenc.ParsesAsSchiChild", "[cenc]")
{
  MP4AtomPtr schi_atom = nullptr;
  REQUIRE((MP4CreateAtom(MP4SchemeInfoAtomType, &schi_atom)) == (MP4NoErr));
  auto *schi                       = reinterpret_cast<MP4SchemeInfoAtomPtr>(schi_atom);
  auto *tenc                       = new_tenc(1);
  tenc->default_crypt_byte_block   = 1;
  tenc->default_skip_byte_block    = 9;
  tenc->default_isProtected        = 1;
  tenc->default_Per_Sample_IV_Size = 8;
  REQUIRE((schi->addAtom(schi, reinterpret_cast<MP4AtomPtr>(tenc))) == (MP4NoErr));

  const auto bytes = serialize_atom(schi_atom);
  CHECK((bytes.size()) == (8u + 32u));

  MP4AtomPtr parsed = parse_atom(bytes);
  REQUIRE((parsed) != (nullptr));
  auto *out = reinterpret_cast<MP4SchemeInfoAtomPtr>(parsed);
  u32 count = 0;
  REQUIRE((MP4GetListEntryCount(out->atomList, &count)) == (MP4NoErr));
  REQUIRE((count) == (1u));
  char *item = nullptr;
  REQUIRE((MP4GetListEntry(out->atomList, 0, &item)) == (MP4NoErr));
  auto *child = reinterpret_cast<MP4TrackEncryptionAtomPtr>(item);
  CHECK((child->type) == (MP4TrackEncryptionAtomType));
  CHECK((child->default_skip_byte_block) == (9u));
  CHECK((child->default_Per_Sample_IV_Size) == (8u));

  schi_atom->destroy(schi_atom);
  parsed->destroy(parsed);
}

namespace
{

constexpr uint8_t kSystemId[16] = {0xED, 0xEF, 0x8B, 0xA9, 0x79, 0xD6, 0x4A, 0xCE,
                                   0xA3, 0xC8, 0x27, 0xDC, 0xD5, 0x1D, 0x21, 0xED};

MP4ProtectionSystemSpecificHeaderAtomPtr new_pssh(uint32_t version)
{
  MP4AtomPtr atom = nullptr;
  CHECK((MP4CreateAtom(MP4ProtectionSystemSpecificHeaderAtomType, &atom)) == (MP4NoErr));
  auto *pssh    = reinterpret_cast<MP4ProtectionSystemSpecificHeaderAtomPtr>(atom);
  pssh->version = version;
  std::copy(kSystemId, kSystemId + 16, pssh->SystemID);
  return pssh;
}

void set_data(MP4ProtectionSystemSpecificHeaderAtomPtr pssh, const std::vector<uint8_t> &data)
{
  pssh->DataSize = static_cast<u32>(data.size());
  pssh->Data     = static_cast<u8 *>(malloc(data.size()));
  std::copy(data.begin(), data.end(), pssh->Data);
}

void set_kids(MP4ProtectionSystemSpecificHeaderAtomPtr pssh, uint32_t count)
{
  pssh->KID_count = count;
  pssh->KIDs      = static_cast<u8 *>(malloc(count * 16));
  for(uint32_t k = 0; k < count; ++k)
  {
    std::fill(pssh->KIDs + k * 16, pssh->KIDs + (k + 1) * 16, static_cast<u8>(0x10 * (k + 1)));
  }
}

std::vector<uint8_t> pssh_header(uint32_t size, uint8_t version)
{
  return {0, 0, 0, static_cast<uint8_t>(size), 'p', 's', 's', 'h', version, 0, 0, 0};
}

MP4Err try_parse(const std::vector<uint8_t> &bytes)
{
  MP4Handle h = nullptr;
  CHECK((MP4NewHandle(static_cast<u32>(bytes.size()), &h)) == (MP4NoErr));
  std::copy(bytes.begin(), bytes.end(), reinterpret_cast<uint8_t *>(*h));
  MP4AtomPtr out = nullptr;
  MP4Err err     = MP4ParseAtomFromHandle(h, &out);
  MP4DisposeHandle(h);
  if(out) out->destroy(out);
  return err;
}

} // namespace

TEST_CASE("CencAtomsPssh.Version0", "[cenc]")
{
  auto *pssh = new_pssh(0);
  set_data(pssh, {0xDE, 0xAD, 0xBE, 0xEF});

  std::vector<uint8_t> expected = pssh_header(12 + 16 + 4 + 4, 0);
  expected.insert(expected.end(), kSystemId, kSystemId + 16);
  expected.insert(expected.end(), {0, 0, 0, 4, 0xDE, 0xAD, 0xBE, 0xEF});

  const auto bytes = serialize_atom(reinterpret_cast<MP4AtomPtr>(pssh));
  CHECK((bytes) == (expected));

  auto *out = reinterpret_cast<MP4ProtectionSystemSpecificHeaderAtomPtr>(parse_atom(bytes));
  REQUIRE((out) != (nullptr));
  CHECK(std::equal(kSystemId, kSystemId + 16, out->SystemID));
  CHECK((out->KID_count) == (0u));
  REQUIRE((out->DataSize) == (4u));
  CHECK((out->Data[0]) == (0xDE));
  CHECK((out->Data[3]) == (0xEF));

  pssh->destroy(reinterpret_cast<MP4AtomPtr>(pssh));
  out->destroy(reinterpret_cast<MP4AtomPtr>(out));
}

TEST_CASE("CencAtomsPssh.Version1WithKids", "[cenc]")
{
  auto *pssh = new_pssh(1);
  set_kids(pssh, 2);
  set_data(pssh, {0x01, 0x02, 0x03});

  std::vector<uint8_t> expected = pssh_header(12 + 16 + 4 + 32 + 4 + 3, 1);
  expected.insert(expected.end(), kSystemId, kSystemId + 16);
  expected.insert(expected.end(), {0, 0, 0, 2});
  expected.insert(expected.end(), 16, 0x10);
  expected.insert(expected.end(), 16, 0x20);
  expected.insert(expected.end(), {0, 0, 0, 3, 0x01, 0x02, 0x03});

  const auto bytes = serialize_atom(reinterpret_cast<MP4AtomPtr>(pssh));
  CHECK((bytes) == (expected));

  auto *out = reinterpret_cast<MP4ProtectionSystemSpecificHeaderAtomPtr>(parse_atom(bytes));
  REQUIRE((out) != (nullptr));
  REQUIRE((out->KID_count) == (2u));
  CHECK((out->KIDs[0]) == (0x10));
  CHECK((out->KIDs[16]) == (0x20));
  CHECK((out->DataSize) == (3u));

  pssh->destroy(reinterpret_cast<MP4AtomPtr>(pssh));
  out->destroy(reinterpret_cast<MP4AtomPtr>(out));
}

TEST_CASE("CencAtomsPssh.Version1EmptyKidListAndData", "[cenc]")
{
  auto *pssh       = new_pssh(1);
  const auto bytes = serialize_atom(reinterpret_cast<MP4AtomPtr>(pssh));
  CHECK((bytes.size()) == (12u + 16u + 4u + 4u));

  auto *out = reinterpret_cast<MP4ProtectionSystemSpecificHeaderAtomPtr>(parse_atom(bytes));
  REQUIRE((out) != (nullptr));
  CHECK((out->KID_count) == (0u));
  CHECK((out->DataSize) == (0u));

  pssh->destroy(reinterpret_cast<MP4AtomPtr>(pssh));
  out->destroy(reinterpret_cast<MP4AtomPtr>(out));
}

TEST_CASE("CencAtomsPssh.SerializeRejectsKidsInVersion0", "[cenc]")
{
  auto *pssh = new_pssh(0);
  set_kids(pssh, 1);
  MP4AtomPtr a = reinterpret_cast<MP4AtomPtr>(pssh);
  REQUIRE((a->calculateSize(a)) == (MP4NoErr));
  std::vector<uint8_t> buf(a->size);
  CHECK((a->serialize(a, reinterpret_cast<char *>(buf.data()))) != (MP4NoErr));
  a->destroy(a);
}

TEST_CASE("CencAtomsPssh.ParseRejectsMalformed", "[cenc]")
{
  // Version 2 is not defined.
  std::vector<uint8_t> v2 = pssh_header(32, 2);
  v2.insert(v2.end(), kSystemId, kSystemId + 16);
  v2.insert(v2.end(), {0, 0, 0, 0});
  CHECK((try_parse(v2)) != (MP4NoErr));

  // KID_count claims more KIDs than the box holds.
  std::vector<uint8_t> big_count = pssh_header(36, 1);
  big_count.insert(big_count.end(), kSystemId, kSystemId + 16);
  big_count.insert(big_count.end(), {0xFF, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0});
  CHECK((try_parse(big_count)) != (MP4NoErr));

  // DataSize larger than the remaining payload.
  std::vector<uint8_t> big_data = pssh_header(36, 0);
  big_data.insert(big_data.end(), kSystemId, kSystemId + 16);
  big_data.insert(big_data.end(), {0, 0, 0, 8, 1, 2, 3, 4});
  CHECK((try_parse(big_data)) != (MP4NoErr));

  // Trailing bytes after Data.
  std::vector<uint8_t> trailing = pssh_header(38, 0);
  trailing.insert(trailing.end(), kSystemId, kSystemId + 16);
  trailing.insert(trailing.end(), {0, 0, 0, 2, 1, 2, 3, 4});
  CHECK((try_parse(trailing)) != (MP4NoErr));
}

namespace
{

using Bytes = std::vector<uint8_t>;

void append(Bytes &b, std::initializer_list<uint8_t> v) { b.insert(b.end(), v); }
void append_fill(Bytes &b, uint8_t value, size_t n) { b.insert(b.end(), n, value); }

Bytes senc_header(uint32_t size, uint8_t version, uint8_t flags)
{
  return {0, 0, 0, static_cast<uint8_t>(size), 's', 'e', 'n', 'c', version, 0, 0, flags};
}

MP4SampleEncryptionAtomPtr new_senc(uint32_t version, uint32_t iv_size, uint32_t use_subsamples)
{
  MP4AtomPtr atom = nullptr;
  CHECK((MP4CreateAtom(MP4SampleEncryptionAtomType, &atom)) == (MP4NoErr));
  auto *senc               = reinterpret_cast<MP4SampleEncryptionAtomPtr>(atom);
  senc->version            = version;
  senc->Per_Sample_IV_Size = iv_size;
  senc->use_subsamples     = use_subsamples;
  return senc;
}

struct SubSpec
{
  uint32_t key_index;
  uint32_t clear;
  uint32_t protected_bytes;
};
struct MultiIvSpec
{
  uint32_t key_index;
  uint8_t fill;
};

MP4Err add_sample(MP4SampleEncryptionAtomPtr senc, uint8_t iv_fill,
                  const std::vector<MultiIvSpec> &ivs, const std::vector<SubSpec> &subs)
{
  MP4SencSample sample = {};
  std::fill(sample.IV, sample.IV + 16, iv_fill);
  sample.multi_IV_count = static_cast<u32>(ivs.size());
  if(!ivs.empty())
  {
    sample.multi_IVs = static_cast<MP4SencMultiIV *>(calloc(ivs.size(), sizeof(MP4SencMultiIV)));
    for(size_t i = 0; i < ivs.size(); ++i)
    {
      sample.multi_IVs[i].key_index = ivs[i].key_index;
      std::fill(sample.multi_IVs[i].IV, sample.multi_IVs[i].IV + 16, ivs[i].fill);
    }
  }
  sample.subsample_count = static_cast<u32>(subs.size());
  if(!subs.empty())
  {
    sample.subsamples =
      static_cast<MP4SencSubsample *>(calloc(subs.size(), sizeof(MP4SencSubsample)));
    for(size_t i = 0; i < subs.size(); ++i)
    {
      sample.subsamples[i] = {subs[i].clear, subs[i].protected_bytes, subs[i].key_index};
    }
  }
  return senc->addSample(senc, &sample);
}

// Parses, re-serializes the undecoded payload, decodes, and re-serializes the decoded samples.
void expect_roundtrip(const Bytes &bytes, uint32_t iv_size, uint32_t use_subsamples,
                      uint32_t sample_count)
{
  MP4AtomPtr parsed = parse_atom(bytes);
  REQUIRE((parsed) != (nullptr));
  auto *senc = reinterpret_cast<MP4SampleEncryptionAtomPtr>(parsed);
  CHECK((senc->sample_count) == (sample_count));
  senc->Per_Sample_IV_Size = iv_size;
  CHECK((serialize_atom(parsed)) == (bytes));

  REQUIRE((senc->decode(senc, iv_size, use_subsamples)) == (MP4NoErr));
  CHECK((senc->samples == nullptr) != (sample_count > 0));
  CHECK((serialize_atom(parsed)) == (bytes));
  parsed->destroy(parsed);
}

} // namespace

TEST_CASE("CencAtomsSenc.Version0Subsamples", "[cenc]")
{
  auto *senc = new_senc(0, 8, 1);
  REQUIRE((add_sample(senc, 0x11, {}, {{0, 5, 100}})) == (MP4NoErr));
  REQUIRE((add_sample(senc, 0x22, {}, {{0, 16, 0}, {0, 0, 0x2000}})) == (MP4NoErr));

  Bytes expected = senc_header(54, 0, 0x02);
  append(expected, {0, 0, 0, 2});
  append_fill(expected, 0x11, 8);
  append(expected, {0, 1, 0, 5, 0, 0, 0, 100});
  append_fill(expected, 0x22, 8);
  append(expected, {0, 2, 0, 16, 0, 0, 0, 0, 0, 0, 0, 0, 0x20, 0});

  CHECK((serialize_atom(reinterpret_cast<MP4AtomPtr>(senc))) == (expected));
  expect_roundtrip(expected, 8, 0, 2);
  senc->destroy(reinterpret_cast<MP4AtomPtr>(senc));
}

TEST_CASE("CencAtomsSenc.Version0NoSubsamples", "[cenc]")
{
  auto *senc = new_senc(0, 16, 0);
  REQUIRE((add_sample(senc, 0xC0, {}, {})) == (MP4NoErr));

  Bytes expected = senc_header(32, 0, 0x00);
  append(expected, {0, 0, 0, 1});
  append_fill(expected, 0xC0, 16);

  CHECK((serialize_atom(reinterpret_cast<MP4AtomPtr>(senc))) == (expected));
  expect_roundtrip(expected, 16, 0, 1);
  senc->destroy(reinterpret_cast<MP4AtomPtr>(senc));
}

TEST_CASE("CencAtomsSenc.Version0ConstantIvSubsamples", "[cenc]")
{
  auto *senc = new_senc(0, 0, 1);
  REQUIRE((add_sample(senc, 0, {}, {{0, 3, 0xFA0}})) == (MP4NoErr));
  REQUIRE((add_sample(senc, 0, {}, {{0, 10, 0x10}})) == (MP4NoErr));

  Bytes expected = senc_header(32, 0, 0x02);
  append(expected, {0, 0, 0, 2});
  append(expected, {0, 1, 0, 3, 0, 0, 0x0F, 0xA0});
  append(expected, {0, 1, 0, 10, 0, 0, 0, 0x10});

  CHECK((serialize_atom(reinterpret_cast<MP4AtomPtr>(senc))) == (expected));
  expect_roundtrip(expected, 0, 0, 2);
  senc->destroy(reinterpret_cast<MP4AtomPtr>(senc));
}

TEST_CASE("CencAtomsSenc.Version1MultiKey", "[cenc]")
{
  auto *senc = new_senc(1, 8, 0);
  REQUIRE((add_sample(senc, 0, {{1, 0xA1}, {3, 0xB3}}, {{1, 10, 160}, {3, 4, 32}, {2, 0, 48}})) ==
          (MP4NoErr));
  REQUIRE((add_sample(senc, 0, {}, {{2, 16, 64}})) == (MP4NoErr));

  Bytes expected = senc_header(80, 1, 0x00);
  append(expected, {0, 0, 0, 2});
  append(expected, {0, 2, 0, 1});
  append_fill(expected, 0xA1, 8);
  append(expected, {0, 3});
  append_fill(expected, 0xB3, 8);
  append(expected, {0, 0, 0, 3});
  append(expected, {0, 1, 0, 10, 0, 0, 0, 160});
  append(expected, {0, 3, 0, 4, 0, 0, 0, 32});
  append(expected, {0, 2, 0, 0, 0, 0, 0, 48});
  append(expected, {0, 0, 0, 0, 0, 1});
  append(expected, {0, 2, 0, 16, 0, 0, 0, 64});

  CHECK((serialize_atom(reinterpret_cast<MP4AtomPtr>(senc))) == (expected));
  expect_roundtrip(expected, 8, 0, 2);
  senc->destroy(reinterpret_cast<MP4AtomPtr>(senc));
}

TEST_CASE("CencAtomsSenc.Version2", "[cenc]")
{
  auto *with_sub = new_senc(2, 8, 1);
  REQUIRE((add_sample(with_sub, 0x33, {}, {{0, 7, 0x100}})) == (MP4NoErr));
  Bytes expected = senc_header(32, 2, 0x00);
  append(expected, {0, 0, 0, 1});
  append_fill(expected, 0x33, 8);
  append(expected, {0, 1, 0, 7, 0, 0, 1, 0});
  CHECK((serialize_atom(reinterpret_cast<MP4AtomPtr>(with_sub))) == (expected));
  expect_roundtrip(expected, 8, 1, 1);
  with_sub->destroy(reinterpret_cast<MP4AtomPtr>(with_sub));

  auto *no_sub = new_senc(2, 16, 0);
  REQUIRE((add_sample(no_sub, 0x44, {}, {})) == (MP4NoErr));
  expected = senc_header(32, 2, 0x00);
  append(expected, {0, 0, 0, 1});
  append_fill(expected, 0x44, 16);
  CHECK((serialize_atom(reinterpret_cast<MP4AtomPtr>(no_sub))) == (expected));
  expect_roundtrip(expected, 16, 0, 1);
  no_sub->destroy(reinterpret_cast<MP4AtomPtr>(no_sub));
}

TEST_CASE("CencAtomsSenc.SerializeRejectsInvalidEntries", "[cenc]")
{
  struct Case
  {
    const char *name;
    uint32_t version, iv_size, use_subsamples;
    std::vector<MultiIvSpec> ivs;
    std::vector<SubSpec> subs;
  };
  const std::vector<Case> cases = {
    {"clear bytes over 16 bits", 0, 8, 1, {}, {{0, 0x10000, 1}}},
    {"zero-length subsample", 0, 8, 1, {}, {{0, 0, 0}}},
    {"subsamples without flag", 0, 8, 0, {}, {{0, 1, 1}}},
    {"multi IV with constant-IV size", 1, 0, 0, {{1, 0xA1}}, {{1, 1, 1}}},
    {"duplicate multi_subindex_IV", 1, 8, 0, {{1, 0xA1}, {1, 0xA2}}, {{1, 1, 1}}},
    {"multi_subindex_IV of zero", 1, 8, 0, {{0, 0xA1}}, {{1, 1, 1}}},
    {"multi IV in version 0", 0, 8, 1, {{1, 0xA1}}, {{0, 1, 1}}},
    {"version 3", 3, 8, 1, {}, {{0, 1, 1}}},
  };
  for(const auto &c : cases)
  {
    INFO(c.name);
    auto *senc = new_senc(c.version, c.iv_size, c.use_subsamples);
    REQUIRE((add_sample(senc, 0x11, c.ivs, c.subs)) == (MP4NoErr));
    MP4AtomPtr a = reinterpret_cast<MP4AtomPtr>(senc);
    REQUIRE((a->calculateSize(a)) == (MP4NoErr));
    Bytes buf(a->size);
    CHECK((a->serialize(a, reinterpret_cast<char *>(buf.data()))) != (MP4NoErr));
    a->destroy(a);
  }
}

TEST_CASE("CencAtomsSenc.ParseRejectsBadHeader", "[cenc]")
{
  Bytes v3 = senc_header(16, 3, 0);
  append(v3, {0, 0, 0, 0});
  CHECK((try_parse(v3)) != (MP4NoErr));

  Bytes override_flag = senc_header(16, 0, 0x01);
  append(override_flag, {0, 0, 0, 0});
  CHECK((try_parse(override_flag)) != (MP4NoErr));

  Bytes subsample_flag_v1 = senc_header(16, 1, 0x02);
  append(subsample_flag_v1, {0, 0, 0, 0});
  CHECK((try_parse(subsample_flag_v1)) != (MP4NoErr));
}

TEST_CASE("CencAtomsSenc.DecodeRejectsMalformedPayload", "[cenc]")
{
  auto decode_fails = [](const Bytes &bytes, uint32_t iv_size, uint32_t use_subsamples)
  {
    MP4AtomPtr parsed = parse_atom(bytes);
    CHECK((parsed) != (nullptr));
    auto *senc       = reinterpret_cast<MP4SampleEncryptionAtomPtr>(parsed);
    const MP4Err err = senc->decode(senc, iv_size, use_subsamples);
    CHECK((senc->samples) == (nullptr));
    parsed->destroy(parsed);
    return err != MP4NoErr;
  };

  // sample_count exceeds the payload.
  Bytes too_many = senc_header(12 + 4 + 8, 0, 0x00);
  append(too_many, {0, 0, 0, 5});
  append_fill(too_many, 0x11, 8);
  CHECK(decode_fails(too_many, 8, 0));

  // Subsample list runs past the end.
  Bytes truncated = senc_header(12 + 4 + 8 + 2 + 6, 0, 0x02);
  append(truncated, {0, 0, 0, 1});
  append_fill(truncated, 0x11, 8);
  append(truncated, {0, 2, 0, 5, 0, 0, 0, 100});
  CHECK(decode_fails(truncated, 8, 0));

  // Trailing bytes after the last sample.
  Bytes trailing = senc_header(12 + 4 + 8 + 1, 0, 0x00);
  append(trailing, {0, 0, 0, 1});
  append_fill(trailing, 0x11, 8);
  append(trailing, {0xFF});
  CHECK(decode_fails(trailing, 8, 0));

  // Entries that would be empty cannot be counted.
  Bytes empty_entries = senc_header(16, 0, 0x00);
  append(empty_entries, {0, 0, 0, 3});
  CHECK(decode_fails(empty_entries, 0, 0));

  // Decoded subsample that is all zero.
  Bytes zero_sub = senc_header(12 + 4 + 8 + 2 + 6, 0, 0x02);
  append(zero_sub, {0, 0, 0, 1});
  append_fill(zero_sub, 0x11, 8);
  append(zero_sub, {0, 1, 0, 0, 0, 0, 0, 0});
  CHECK(decode_fails(zero_sub, 8, 0));

  // Invalid IV size.
  Bytes ok = senc_header(12 + 4 + 8, 0, 0x00);
  append(ok, {0, 0, 0, 1});
  append_fill(ok, 0x11, 8);
  CHECK(decode_fails(ok, 4, 0));
}

TEST_CASE("CencAtomsSenc.DecodeTwiceFails", "[cenc]")
{
  Bytes bytes = senc_header(12 + 4 + 8, 0, 0x00);
  append(bytes, {0, 0, 0, 1});
  append_fill(bytes, 0x11, 8);
  MP4AtomPtr parsed = parse_atom(bytes);
  auto *senc        = reinterpret_cast<MP4SampleEncryptionAtomPtr>(parsed);
  REQUIRE((senc->decode(senc, 8, 0)) == (MP4NoErr));
  CHECK((senc->decode(senc, 8, 0)) != (MP4NoErr));
  parsed->destroy(parsed);
}

namespace
{

MP4SampleAuxiliaryInformationSizesAtomPtr new_saiz()
{
  MP4AtomPtr atom = nullptr;
  CHECK((MP4CreateAtom(MP4SampleAuxiliaryInformationSizesAtomType, &atom)) == (MP4NoErr));
  return reinterpret_cast<MP4SampleAuxiliaryInformationSizesAtomPtr>(atom);
}

void set_sizes(MP4SampleAuxiliaryInformationSizesAtomPtr saiz, const std::vector<uint32_t> &sizes)
{
  saiz->default_sample_info_size = 0;
  saiz->sample_count             = static_cast<u32>(sizes.size());
  saiz->sample_info_sizes        = static_cast<u32 *>(malloc(sizes.size() * sizeof(u32)));
  std::copy(sizes.begin(), sizes.end(), saiz->sample_info_sizes);
}

Bytes saiz_header(uint32_t size, uint8_t version, uint8_t flags = 0)
{
  return {0, 0, 0, static_cast<uint8_t>(size), 's', 'a', 'i', 'z', version, 0, 0, flags};
}

// Serializes and returns the written version byte.
uint8_t saiz_version_of(MP4SampleAuxiliaryInformationSizesAtomPtr saiz)
{
  const Bytes bytes = serialize_atom(reinterpret_cast<MP4AtomPtr>(saiz));
  return bytes[8];
}

} // namespace

TEST_CASE("CencAtomsSaiz.Version0DefaultSize", "[cenc]")
{
  auto *saiz                     = new_saiz();
  saiz->default_sample_info_size = 24;
  saiz->sample_count             = 5;

  Bytes expected = saiz_header(17, 0);
  append(expected, {24, 0, 0, 0, 5});
  CHECK((serialize_atom(reinterpret_cast<MP4AtomPtr>(saiz))) == (expected));
  saiz->destroy(reinterpret_cast<MP4AtomPtr>(saiz));
}

TEST_CASE("CencAtomsSaiz.Version0ExplicitSizes", "[cenc]")
{
  auto *saiz = new_saiz();
  set_sizes(saiz, {10, 255, 0});

  Bytes expected = saiz_header(20, 0);
  append(expected, {0, 0, 0, 0, 3, 10, 255, 0});
  CHECK((serialize_atom(reinterpret_cast<MP4AtomPtr>(saiz))) == (expected));
  saiz->destroy(reinterpret_cast<MP4AtomPtr>(saiz));
}

TEST_CASE("CencAtomsSaiz.Version1ExplicitSizes", "[cenc]")
{
  auto *saiz = new_saiz();
  set_sizes(saiz, {10, 256, 300});

  Bytes expected = saiz_header(24, 1);
  append(expected, {0, 0, 0, 0, 0, 3, 0, 10, 1, 0, 1, 44});
  CHECK((serialize_atom(reinterpret_cast<MP4AtomPtr>(saiz))) == (expected));
  saiz->destroy(reinterpret_cast<MP4AtomPtr>(saiz));
}

TEST_CASE("CencAtomsSaiz.Version2ExplicitSizes", "[cenc]")
{
  auto *saiz = new_saiz();
  set_sizes(saiz, {1, 65536});

  Bytes expected = saiz_header(28, 2);
  append(expected, {0, 0, 0, 0, 0, 0, 0, 2});
  append(expected, {0, 0, 0, 1, 0, 1, 0, 0});
  CHECK((serialize_atom(reinterpret_cast<MP4AtomPtr>(saiz))) == (expected));
  saiz->destroy(reinterpret_cast<MP4AtomPtr>(saiz));
}

TEST_CASE("CencAtomsSaiz.VersionFollowsLargestSize", "[cenc]")
{
  const struct
  {
    uint32_t largest;
    uint8_t version;
  } cases[] = {{255, 0}, {256, 1}, {65535, 1}, {65536, 2}};
  for(const auto &c : cases)
  {
    INFO(c.largest);
    auto *explicit_sizes = new_saiz();
    set_sizes(explicit_sizes, {1, c.largest});
    CHECK((saiz_version_of(explicit_sizes)) == (c.version));
    CHECK((explicit_sizes->requiredVersion(reinterpret_cast<MP4AtomPtr>(explicit_sizes))) ==
          (c.version));
    explicit_sizes->destroy(reinterpret_cast<MP4AtomPtr>(explicit_sizes));

    auto *by_default                     = new_saiz();
    by_default->default_sample_info_size = c.largest;
    by_default->sample_count             = 2;
    CHECK((saiz_version_of(by_default)) == (c.version));
    by_default->destroy(reinterpret_cast<MP4AtomPtr>(by_default));
  }
}

TEST_CASE("CencAtomsSaiz.DefaultSizeWidths", "[cenc]")
{
  auto *v1                     = new_saiz();
  v1->default_sample_info_size = 256;
  v1->sample_count             = 7;
  Bytes expected               = saiz_header(18, 1);
  append(expected, {1, 0, 0, 0, 0, 7});
  CHECK((serialize_atom(reinterpret_cast<MP4AtomPtr>(v1))) == (expected));
  v1->destroy(reinterpret_cast<MP4AtomPtr>(v1));

  auto *v2                     = new_saiz();
  v2->default_sample_info_size = 65536;
  v2->sample_count             = 7;
  expected                     = saiz_header(20, 2);
  append(expected, {0, 1, 0, 0, 0, 0, 0, 7});
  CHECK((serialize_atom(reinterpret_cast<MP4AtomPtr>(v2))) == (expected));
  v2->destroy(reinterpret_cast<MP4AtomPtr>(v2));
}

TEST_CASE("CencAtomsSaiz.AuxInfoTypeFields", "[cenc]")
{
  auto *saiz                     = new_saiz();
  saiz->flags                    = 1;
  saiz->aux_info_type            = MP4_FOUR_CHAR_CODE('c', 'b', 'c', 's');
  saiz->aux_info_type_parameter  = 1;
  saiz->default_sample_info_size = 20;
  saiz->sample_count             = 2;

  Bytes expected = saiz_header(25, 0, 1);
  append(expected, {'c', 'b', 'c', 's', 0, 0, 0, 1, 20, 0, 0, 0, 2});
  const Bytes bytes = serialize_atom(reinterpret_cast<MP4AtomPtr>(saiz));
  CHECK((bytes) == (expected));

  auto *out = reinterpret_cast<MP4SampleAuxiliaryInformationSizesAtomPtr>(parse_atom(bytes));
  REQUIRE((out) != (nullptr));
  CHECK((out->aux_info_type) == (saiz->aux_info_type));
  CHECK((out->aux_info_type_parameter) == (1u));
  CHECK((out->default_sample_info_size) == (20u));
  saiz->destroy(reinterpret_cast<MP4AtomPtr>(saiz));
  out->destroy(reinterpret_cast<MP4AtomPtr>(out));
}

TEST_CASE("CencAtomsSaiz.ParseRoundTripKeepsVersion", "[cenc]")
{
  // Version 1 with sizes that would fit version 0 stays version 1.
  Bytes v1_small = saiz_header(22, 1);
  append(v1_small, {0, 0, 0, 0, 0, 2, 0, 3, 0, 4});
  MP4AtomPtr parsed = parse_atom(v1_small);
  REQUIRE((parsed) != (nullptr));
  auto *saiz = reinterpret_cast<MP4SampleAuxiliaryInformationSizesAtomPtr>(parsed);
  REQUIRE((saiz->sample_count) == (2u));
  CHECK((saiz->sample_info_sizes[0]) == (3u));
  CHECK((saiz->sample_info_sizes[1]) == (4u));
  CHECK((serialize_atom(parsed)) == (v1_small));
  parsed->destroy(parsed);

  Bytes v2 = saiz_header(28, 2);
  append(v2, {0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0, 7, 0, 2, 0, 0});
  parsed = parse_atom(v2);
  REQUIRE((parsed) != (nullptr));
  saiz = reinterpret_cast<MP4SampleAuxiliaryInformationSizesAtomPtr>(parsed);
  CHECK((saiz->sample_info_sizes[1]) == (0x20000u));
  CHECK((serialize_atom(parsed)) == (v2));
  parsed->destroy(parsed);
}

TEST_CASE("CencAtomsSaiz.AddSizesKeepsWideValues", "[cenc]")
{
  auto *saiz  = new_saiz();
  MP4Handle h = nullptr;
  REQUIRE((MP4NewHandle(3 * sizeof(u32), &h)) == (MP4NoErr));
  const uint32_t wide[3] = {10, 70000, 300};
  memcpy(*h, wide, sizeof(wide));
  REQUIRE((saiz->addSizes(reinterpret_cast<MP4AtomPtr>(saiz), 3, h)) == (MP4NoErr));
  MP4DisposeHandle(h);

  REQUIRE((saiz->sample_count) == (3u));
  CHECK((saiz->sample_info_sizes[1]) == (70000u));
  CHECK((saiz_version_of(saiz)) == (2));
  saiz->destroy(reinterpret_cast<MP4AtomPtr>(saiz));
}

TEST_CASE("CencAtomsSaiz.MergeSizes", "[cenc]")
{
  auto *a                        = new_saiz();
  a->default_sample_info_size    = 100;
  a->sample_count                = 2;
  auto *same                     = new_saiz();
  same->default_sample_info_size = 100;
  same->sample_count             = 3;
  REQUIRE((a->mergeSizes(reinterpret_cast<MP4AtomPtr>(a), reinterpret_cast<MP4AtomPtr>(same))) ==
          (MP4NoErr));
  CHECK((a->default_sample_info_size) == (100u));
  CHECK((a->sample_count) == (5u));

  auto *other = new_saiz();
  set_sizes(other, {300, 5});
  REQUIRE((a->mergeSizes(reinterpret_cast<MP4AtomPtr>(a), reinterpret_cast<MP4AtomPtr>(other))) ==
          (MP4NoErr));
  REQUIRE((a->default_sample_info_size) == (0u));
  REQUIRE((a->sample_count) == (7u));
  const uint32_t expected[7] = {100, 100, 100, 100, 100, 300, 5};
  CHECK(std::equal(expected, expected + 7, a->sample_info_sizes));
  CHECK((saiz_version_of(a)) == (1));

  a->destroy(reinterpret_cast<MP4AtomPtr>(a));
  same->destroy(reinterpret_cast<MP4AtomPtr>(same));
  other->destroy(reinterpret_cast<MP4AtomPtr>(other));
}

TEST_CASE("CencAtomsSaiz.SerializeRejectsMissingSizes", "[cenc]")
{
  auto *saiz         = new_saiz();
  saiz->sample_count = 4;
  MP4AtomPtr a       = reinterpret_cast<MP4AtomPtr>(saiz);
  REQUIRE((a->calculateSize(a)) == (MP4NoErr));
  Bytes buf(a->size);
  CHECK((a->serialize(a, reinterpret_cast<char *>(buf.data()))) != (MP4NoErr));
  a->destroy(a);
}

TEST_CASE("CencAtomsSaiz.ParseRejectsMalformed", "[cenc]")
{
  Bytes v3 = saiz_header(17, 3);
  append(v3, {1, 0, 0, 0, 1});
  CHECK((try_parse(v3)) != (MP4NoErr));

  // sample_count larger than the sizes present.
  Bytes truncated = saiz_header(20, 1);
  append(truncated, {0, 0, 0, 0, 0, 9, 0, 3});
  CHECK((try_parse(truncated)) != (MP4NoErr));

  // Huge sample_count must fail before allocating.
  Bytes huge = saiz_header(17, 2);
  append(huge, {0, 0, 0, 0, 0xFF, 0xFF, 0xFF, 0xFF});
  CHECK((try_parse(huge)) != (MP4NoErr));

  // Bytes left over after the sizes.
  Bytes trailing = saiz_header(20, 0);
  append(trailing, {0, 0, 0, 0, 1, 7, 9, 9});
  CHECK((try_parse(trailing)) != (MP4NoErr));
}

namespace
{

ISOCencKeyEntry make_key(uint8_t kid_fill, uint32_t iv_size, uint32_t constant_iv_size,
                         uint8_t constant_iv_fill)
{
  ISOCencKeyEntry key    = {};
  key.Per_Sample_IV_Size = iv_size;
  std::fill(key.KID, key.KID + 16, kid_fill);
  key.constant_IV_size = constant_iv_size;
  std::fill(key.constant_IV, key.constant_IV + 16, constant_iv_fill);
  return key;
}

Bytes serialize_seig(const ISOCencGroupEntry &entry)
{
  MP4Handle h = nullptr;
  CHECK((MP4NewHandle(0, &h)) == (MP4NoErr));
  CHECK((ISOSerializeCencGroupEntry(&entry, h)) == (MP4NoErr));
  u32 size = 0;
  CHECK((MP4GetHandleSize(h, &size)) == (MP4NoErr));
  Bytes out(reinterpret_cast<uint8_t *>(*h), reinterpret_cast<uint8_t *>(*h) + size);
  MP4DisposeHandle(h);
  return out;
}

MP4Err parse_seig(const Bytes &bytes, ISOCencGroupEntry *out)
{
  MP4Handle h = nullptr;
  CHECK((MP4NewHandle(static_cast<u32>(bytes.size()), &h)) == (MP4NoErr));
  if(!bytes.empty()) std::copy(bytes.begin(), bytes.end(), reinterpret_cast<uint8_t *>(*h));
  MP4Err err = ISOParseCencGroupEntry(h, out);
  MP4DisposeHandle(h);
  return err;
}

} // namespace

TEST_CASE("CencAtomsSeig.SingleKeyConstantIv", "[cenc]")
{
  ISOCencKeyEntry key     = make_key(0x01, 0, 16, 0xA0);
  ISOCencGroupEntry entry = {0, 1, 9, 1, 1, &key};

  Bytes expected = {0x00, 0x19, 0x01, 0x00};
  append_fill(expected, 0x01, 16);
  append(expected, {16});
  append_fill(expected, 0xA0, 16);
  CHECK((serialize_seig(entry)) == (expected));

  ISOCencGroupEntry out;
  REQUIRE((parse_seig(expected, &out)) == (MP4NoErr));
  CHECK((out.multi_key_flag) == (0u));
  CHECK((out.crypt_byte_block) == (1u));
  CHECK((out.skip_byte_block) == (9u));
  CHECK((out.isProtected) == (1u));
  REQUIRE((out.key_count) == (1u));
  CHECK((out.keys[0].constant_IV_size) == (16u));
  CHECK((out.keys[0].KID[15]) == (0x01));
  CHECK((out.keys[0].constant_IV[0]) == (0xA0));
  ISOFreeCencGroupEntry(&out);
}

TEST_CASE("CencAtomsSeig.SingleKeyPerSampleIvHasNoConstantIv", "[cenc]")
{
  ISOCencKeyEntry key     = make_key(0x02, 8, 0, 0);
  ISOCencGroupEntry entry = {0, 0, 0, 1, 1, &key};

  Bytes expected = {0x00, 0x00, 0x01, 0x08};
  append_fill(expected, 0x02, 16);
  CHECK((serialize_seig(entry)) == (expected));
}

TEST_CASE("CencAtomsSeig.UnprotectedEntryKeepsConstantIvSize", "[cenc]")
{
  ISOCencKeyEntry key     = make_key(0x00, 0, 0, 0);
  ISOCencGroupEntry entry = {0, 0, 0, 0, 1, &key};

  Bytes expected = {0x00, 0x00, 0x00, 0x00};
  append_fill(expected, 0x00, 16);
  append(expected, {0});
  CHECK((serialize_seig(entry)) == (expected));

  ISOCencGroupEntry out;
  REQUIRE((parse_seig(expected, &out)) == (MP4NoErr));
  CHECK((out.isProtected) == (0u));
  CHECK((out.keys[0].constant_IV_size) == (0u));
  ISOFreeCencGroupEntry(&out);
}

TEST_CASE("CencAtomsSeig.MultiKeyMixedIv", "[cenc]")
{
  ISOCencKeyEntry keys[3] = {make_key(0x11, 0, 16, 0xA1), make_key(0x22, 0, 16, 0xA2),
                             make_key(0x33, 16, 0, 0)};
  ISOCencGroupEntry entry = {1, 1, 9, 1, 3, keys};

  Bytes expected = {0x80, 0x19, 0x01, 0x00, 0x03};
  for(int k = 0; k < 2; ++k)
  {
    append(expected, {0});
    append_fill(expected, static_cast<uint8_t>(0x11 * (k + 1)), 16);
    append(expected, {16});
    append_fill(expected, static_cast<uint8_t>(0xA1 + k), 16);
  }
  append(expected, {16});
  append_fill(expected, 0x33, 16);
  CHECK((expected.size()) == (5u + 34u + 34u + 17u));
  CHECK((serialize_seig(entry)) == (expected));

  ISOCencGroupEntry out;
  REQUIRE((parse_seig(expected, &out)) == (MP4NoErr));
  CHECK((out.multi_key_flag) == (1u));
  REQUIRE((out.key_count) == (3u));
  CHECK((out.keys[1].constant_IV[0]) == (0xA2));
  CHECK((out.keys[2].Per_Sample_IV_Size) == (16u));
  CHECK((out.keys[2].constant_IV_size) == (0u));
  ISOFreeCencGroupEntry(&out);
}

TEST_CASE("CencAtomsSeig.ParseIgnoresTrailingBytes", "[cenc]")
{
  ISOCencKeyEntry key     = make_key(0x01, 8, 0, 0);
  ISOCencGroupEntry entry = {0, 1, 9, 1, 1, &key};
  Bytes bytes             = serialize_seig(entry);
  append(bytes, {0xDE, 0xAD});

  ISOCencGroupEntry out;
  REQUIRE((parse_seig(bytes, &out)) == (MP4NoErr));
  CHECK((out.key_count) == (1u));
  ISOFreeCencGroupEntry(&out);
}

TEST_CASE("CencAtomsSeig.SerializeRejectsInvalidEntries", "[cenc]")
{
  ISOCencKeyEntry good             = make_key(0x01, 8, 0, 0);
  ISOCencKeyEntry bad_iv           = make_key(0x01, 4, 0, 0);
  ISOCencKeyEntry big_constant     = make_key(0x01, 0, 17, 0);
  ISOCencKeyEntry odd_constant     = make_key(0x01, 0, 12, 0);
  ISOCencKeyEntry constant_with_iv = make_key(0x01, 8, 4, 0);
  ISOCencKeyEntry two[2]           = {good, good};

  struct Case
  {
    const char *name;
    ISOCencGroupEntry entry;
  };
  const Case cases[] = {
    {"single key with key_count 2", {0, 0, 0, 1, 2, two}},
    {"single key with key_count 0", {0, 0, 0, 1, 0, nullptr}},
    {"multi_key_flag 2", {2, 0, 0, 1, 1, &good}},
    {"missing keys", {1, 0, 0, 1, 1, nullptr}},
    {"crypt_byte_block 16", {0, 16, 0, 1, 1, &good}},
    {"skip_byte_block 16", {0, 0, 16, 1, 1, &good}},
    {"isProtected 2", {0, 0, 0, 2, 1, &good}},
    {"IV size 4", {0, 0, 0, 1, 1, &bad_iv}},
    {"constant IV size 17", {0, 0, 0, 1, 1, &big_constant}},
    {"constant IV size 12", {0, 0, 0, 1, 1, &odd_constant}},
    {"constant IV with per-sample IV", {0, 0, 0, 1, 1, &constant_with_iv}},
  };
  for(const auto &c : cases)
  {
    INFO(c.name);
    MP4Handle h = nullptr;
    REQUIRE((MP4NewHandle(0, &h)) == (MP4NoErr));
    CHECK((ISOSerializeCencGroupEntry(&c.entry, h)) != (MP4NoErr));
    MP4DisposeHandle(h);
  }
}

TEST_CASE("CencAtomsSeig.ParseRejectsMalformed", "[cenc]")
{
  ISOCencGroupEntry out;
  CHECK((parse_seig({}, &out)) != (MP4NoErr));
  CHECK((parse_seig({0x00, 0x19}, &out)) != (MP4NoErr));

  // Multi-key with a key_count that the payload cannot hold.
  Bytes big_count = {0x80, 0x19, 0x01, 0xFF, 0xFF};
  append_fill(big_count, 0x01, 17);
  CHECK((parse_seig(big_count, &out)) != (MP4NoErr));

  // Truncated constant IV.
  Bytes truncated = {0x00, 0x19, 0x01, 0x00};
  append_fill(truncated, 0x01, 16);
  append(truncated, {16});
  append_fill(truncated, 0xA0, 8);
  CHECK((parse_seig(truncated, &out)) != (MP4NoErr));

  // IV size 4.
  Bytes bad_iv = {0x00, 0x19, 0x01, 0x04};
  append_fill(bad_iv, 0x01, 16);
  CHECK((parse_seig(bad_iv, &out)) != (MP4NoErr));

  // Constant IV size 17.
  Bytes big_constant = {0x00, 0x19, 0x01, 0x00};
  append_fill(big_constant, 0x01, 16);
  append(big_constant, {17});
  append_fill(big_constant, 0xA0, 17);
  CHECK((parse_seig(big_constant, &out)) != (MP4NoErr));

  // isProtected 2.
  Bytes bad_protected = {0x00, 0x19, 0x02, 0x08};
  append_fill(bad_protected, 0x01, 16);
  CHECK((parse_seig(bad_protected, &out)) != (MP4NoErr));
}

TEST_CASE("CencAtomsSeig.RoundTripThroughSampleGroupDescription", "[cenc]")
{
  MP4Movie movie = nullptr;
  REQUIRE((MP4NewMovie(&movie, 1, 0xff, 0xff, 0xff, 0xff, 0xff)) == (MP4NoErr));
  MP4Track track = nullptr;
  REQUIRE((MP4NewMovieTrack(movie, MP4NewTrackIsVisual, &track)) == (MP4NoErr));
  MP4Media media = nullptr;
  REQUIRE((MP4NewTrackMedia(track, &media, MP4VisualHandlerType, 30000, nullptr)) == (MP4NoErr));

  const u32 seig                     = MP4_FOUR_CHAR_CODE('s', 'e', 'i', 'g');
  ISOCencKeyEntry single_key         = make_key(0x01, 0, 16, 0xA0);
  ISOCencKeyEntry multi_keys[2]      = {make_key(0x11, 0, 16, 0xA1), make_key(0x22, 16, 0, 0)};
  const ISOCencGroupEntry entries[2] = {{0, 1, 9, 1, 1, &single_key}, {1, 1, 9, 1, 2, multi_keys}};

  for(u32 i = 0; i < 2; ++i)
  {
    MP4Handle h = nullptr;
    REQUIRE((MP4NewHandle(0, &h)) == (MP4NoErr));
    REQUIRE((ISOSerializeCencGroupEntry(&entries[i], h)) == (MP4NoErr));
    u32 index = 0;
    REQUIRE((ISOAddGroupDescription(media, seig, h, &index)) == (MP4NoErr));
    CHECK((index) == (i + 1));
    MP4DisposeHandle(h);
  }

  u32 count = 0;
  REQUIRE((ISOGetGroupDescriptionEntryCount(media, seig, &count)) == (MP4NoErr));
  REQUIRE((count) == (2u));

  for(u32 i = 0; i < 2; ++i)
  {
    MP4Handle h = nullptr;
    REQUIRE((MP4NewHandle(0, &h)) == (MP4NoErr));
    REQUIRE((ISOGetGroupDescription(media, seig, i + 1, h)) == (MP4NoErr));
    u32 size = 0;
    REQUIRE((MP4GetHandleSize(h, &size)) == (MP4NoErr));
    const Bytes stored(reinterpret_cast<uint8_t *>(*h), reinterpret_cast<uint8_t *>(*h) + size);
    CHECK((stored) == (serialize_seig(entries[i])));
    MP4DisposeHandle(h);
  }
  MP4DisposeMovie(movie);
}

namespace
{

MP4SampleAuxiliaryInformationOffsetsAtomPtr new_saio()
{
  MP4AtomPtr atom = nullptr;
  CHECK((MP4CreateAtom(MP4SampleAuxiliaryInformationOffsetsAtomType, &atom)) == (MP4NoErr));
  return reinterpret_cast<MP4SampleAuxiliaryInformationOffsetsAtomPtr>(atom);
}

void set_offsets(MP4SampleAuxiliaryInformationOffsetsAtomPtr saio,
                 const std::vector<uint64_t> &offsets)
{
  saio->entry_count = static_cast<u32>(offsets.size());
  saio->offsets     = static_cast<u64 *>(malloc(offsets.size() * sizeof(u64)));
  std::copy(offsets.begin(), offsets.end(), saio->offsets);
}

Bytes saio_header(uint32_t size, uint8_t version, uint8_t flags = 0)
{
  return {0, 0, 0, static_cast<uint8_t>(size), 's', 'a', 'i', 'o', version, 0, 0, flags};
}

} // namespace

TEST_CASE("CencAtomsSaio.Version0Offsets", "[cenc]")
{
  auto *saio = new_saio();
  set_offsets(saio, {100, 200});

  Bytes expected = saio_header(24, 0);
  append(expected, {0, 0, 0, 2, 0, 0, 0, 100, 0, 0, 0, 200});
  CHECK((serialize_atom(reinterpret_cast<MP4AtomPtr>(saio))) == (expected));
  saio->destroy(reinterpret_cast<MP4AtomPtr>(saio));
}

TEST_CASE("CencAtomsSaio.Version1WhenOffsetExceeds32Bits", "[cenc]")
{
  auto *saio = new_saio();
  set_offsets(saio, {100, 0x100000000ULL});

  Bytes expected = saio_header(32, 1);
  append(expected, {0, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 100, 0, 0, 0, 1, 0, 0, 0, 0});
  CHECK((serialize_atom(reinterpret_cast<MP4AtomPtr>(saio))) == (expected));
  saio->destroy(reinterpret_cast<MP4AtomPtr>(saio));
}

TEST_CASE("CencAtomsSaio.VersionBoundaryAndAdditionalOffset", "[cenc]")
{
  const struct
  {
    uint64_t offset;
    uint64_t additional;
    uint8_t version;
  } cases[] = {
    {0xFFFFFFFFULL, 0, 0},
    {0x100000000ULL, 0, 1},
    {0xFFFFFFFFULL, 1, 1},
    {10, 5, 0},
  };
  for(const auto &c : cases)
  {
    INFO(c.offset);
    auto *saio = new_saio();
    set_offsets(saio, {c.offset});
    saio->additionalOffset = c.additional;
    const Bytes bytes      = serialize_atom(reinterpret_cast<MP4AtomPtr>(saio));
    CHECK((bytes[8]) == (c.version));
    const uint64_t total = c.offset + c.additional;
    if(c.version == 0)
    {
      CHECK((bytes.size()) == (20u));
      CHECK((bytes[19]) == (total & 0xFF));
    }
    else
    {
      REQUIRE((bytes.size()) == (24u));
      CHECK((bytes[19]) == ((total >> 32) & 0xFF));
      CHECK((bytes[23]) == (total & 0xFF));
    }
    saio->destroy(reinterpret_cast<MP4AtomPtr>(saio));
  }
}

TEST_CASE("CencAtomsSaio.AuxInfoTypeFields", "[cenc]")
{
  auto *saio                    = new_saio();
  saio->flags                   = 1;
  saio->aux_info_type           = MP4_FOUR_CHAR_CODE('c', 'b', 'c', 's');
  saio->aux_info_type_parameter = 1;
  set_offsets(saio, {7});

  Bytes expected = saio_header(28, 0, 1);
  append(expected, {'c', 'b', 'c', 's', 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 7});
  const Bytes bytes = serialize_atom(reinterpret_cast<MP4AtomPtr>(saio));
  CHECK((bytes) == (expected));

  auto *out = reinterpret_cast<MP4SampleAuxiliaryInformationOffsetsAtomPtr>(parse_atom(bytes));
  REQUIRE((out) != (nullptr));
  CHECK((out->aux_info_type) == (saio->aux_info_type));
  CHECK((out->aux_info_type_parameter) == (1u));
  REQUIRE((out->entry_count) == (1u));
  CHECK((out->offsets[0]) == (7u));
  saio->destroy(reinterpret_cast<MP4AtomPtr>(saio));
  out->destroy(reinterpret_cast<MP4AtomPtr>(out));
}

TEST_CASE("CencAtomsSaio.ParseRoundTripKeepsVersion", "[cenc]")
{
  // Version 1 with offsets that would fit version 0 stays version 1.
  Bytes v1_small = saio_header(24, 1);
  append(v1_small, {0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 1, 0});
  MP4AtomPtr parsed = parse_atom(v1_small);
  REQUIRE((parsed) != (nullptr));
  auto *saio = reinterpret_cast<MP4SampleAuxiliaryInformationOffsetsAtomPtr>(parsed);
  REQUIRE((saio->entry_count) == (1u));
  CHECK((saio->offsets[0]) == (0x100u));
  CHECK((serialize_atom(parsed)) == (v1_small));
  parsed->destroy(parsed);

  Bytes v1_wide = saio_header(24, 1);
  append(v1_wide, {0, 0, 0, 1, 0, 0, 0, 2, 0, 0, 0, 3});
  parsed = parse_atom(v1_wide);
  REQUIRE((parsed) != (nullptr));
  saio = reinterpret_cast<MP4SampleAuxiliaryInformationOffsetsAtomPtr>(parsed);
  CHECK((saio->offsets[0]) == (0x200000003ULL));
  CHECK((serialize_atom(parsed)) == (v1_wide));
  parsed->destroy(parsed);
}

TEST_CASE("CencAtomsSaio.AddOffsetsAccumulatesSizes", "[cenc]")
{
  auto *saio        = new_saio();
  saio->totalOffset = 1000;
  MP4Handle h       = nullptr;
  REQUIRE((MP4NewHandle(3 * sizeof(u32), &h)) == (MP4NoErr));
  const uint32_t sizes[3] = {10, 20, 30};
  memcpy(*h, sizes, sizeof(sizes));
  REQUIRE((saio->addOffsets(reinterpret_cast<MP4AtomPtr>(saio), 3, h)) == (MP4NoErr));
  MP4DisposeHandle(h);

  REQUIRE((saio->entry_count) == (3u));
  CHECK((saio->offsets[0]) == (1000u));
  CHECK((saio->offsets[1]) == (1010u));
  CHECK((saio->offsets[2]) == (1030u));
  CHECK((saio->totalOffset) == (1060u));
  saio->destroy(reinterpret_cast<MP4AtomPtr>(saio));
}

TEST_CASE("CencAtomsSaio.MergeOffsetsAppliesBase", "[cenc]")
{
  auto *a = new_saio();
  set_offsets(a, {5});
  auto *b = new_saio();
  set_offsets(b, {10, 20});
  b->totalOffset = 99;
  REQUIRE((a->mergeOffsets(reinterpret_cast<MP4AtomPtr>(a), reinterpret_cast<MP4AtomPtr>(b),
                           1000)) == (MP4NoErr));
  REQUIRE((a->entry_count) == (3u));
  CHECK((a->offsets[1]) == (1010u));
  CHECK((a->offsets[2]) == (1020u));
  CHECK((a->totalOffset) == (99u));
  a->destroy(reinterpret_cast<MP4AtomPtr>(a));
  b->destroy(reinterpret_cast<MP4AtomPtr>(b));
}

TEST_CASE("CencAtomsSaio.MdatMovedStaysInBounds", "[cenc]")
{
  auto *empty = new_saio();
  CHECK((empty->mdatMoved(reinterpret_cast<MP4AtomPtr>(empty), 0, 100, 8)) == (MP4NoErr));
  empty->destroy(reinterpret_cast<MP4AtomPtr>(empty));

  // The slot just past the last entry holds an in-range value that must stay untouched.
  auto *saio = new_saio();
  set_offsets(saio, {10, 500, 20});
  saio->offsets    = static_cast<u64 *>(realloc(saio->offsets, 4 * sizeof(u64)));
  saio->offsets[3] = 50;
  CHECK((saio->mdatMoved(reinterpret_cast<MP4AtomPtr>(saio), 0, 100, 8)) == (MP4NoErr));
  CHECK((saio->offsets[0]) == (18u));
  CHECK((saio->offsets[1]) == (500u));
  CHECK((saio->offsets[2]) == (28u));
  CHECK((saio->offsets[3]) == (50u));
  saio->destroy(reinterpret_cast<MP4AtomPtr>(saio));
}

TEST_CASE("CencAtomsSaio.SerializeRejectsMissingOffsets", "[cenc]")
{
  auto *saio        = new_saio();
  saio->entry_count = 3;
  MP4AtomPtr a      = reinterpret_cast<MP4AtomPtr>(saio);
  REQUIRE((a->calculateSize(a)) == (MP4NoErr));
  Bytes buf(a->size);
  CHECK((a->serialize(a, reinterpret_cast<char *>(buf.data()))) != (MP4NoErr));
  a->destroy(a);
}

TEST_CASE("CencAtomsSaio.ParseRejectsMalformed", "[cenc]")
{
  Bytes v2 = saio_header(16, 2);
  append(v2, {0, 0, 0, 0});
  CHECK((try_parse(v2)) != (MP4NoErr));

  // entry_count larger than the offsets present, for both versions.
  Bytes v0_short = saio_header(20, 0);
  append(v0_short, {0, 0, 0, 5, 0, 0, 0, 1});
  CHECK((try_parse(v0_short)) != (MP4NoErr));
  Bytes v1_short = saio_header(20, 1);
  append(v1_short, {0, 0, 0, 1, 0, 0, 0, 1});
  CHECK((try_parse(v1_short)) != (MP4NoErr));

  // Huge entry_count must fail before allocating.
  Bytes huge = saio_header(16, 1);
  append(huge, {0xFF, 0xFF, 0xFF, 0xFF});
  CHECK((try_parse(huge)) != (MP4NoErr));

  // Bytes left over after the offsets.
  Bytes trailing = saio_header(24, 0);
  append(trailing, {0, 0, 0, 1, 0, 0, 0, 7, 9, 9, 9, 9});
  CHECK((try_parse(trailing)) != (MP4NoErr));
}
