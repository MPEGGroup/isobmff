/**
 * @file SampleEncryptionAtom.c
 * @brief Implements functions for reading and writing SampleEncryptionBox ('senc') instances,
 * ISO/IEC 23001-7 (CENC) 7.2, versions 0, 1 (multi-key) and 2.
 */

#include "MP4Atoms.h"
#include <stdlib.h>
#include <string.h>

#define SENC_FLAG_SUBSAMPLES 0x2
#define SENC_MAX_IV_SIZE 16

static u32 usesSubsamples(MP4SampleEncryptionAtomPtr self)
{
  return self->version == 1 ? 1 : self->use_subsamples;
}

static void freeSamples(MP4SencSample *samples, u32 count)
{
  u32 i;
  if(samples == NULL) return;
  for(i = 0; i < count; i++)
  {
    free(samples[i].multi_IVs);
    free(samples[i].subsamples);
  }
  free(samples);
}

static int validIVSize(u32 size) { return size == 0 || size == 8 || size == 16; }

static MP4Err checkSample(MP4SampleEncryptionAtomPtr self, const MP4SencSample *sample)
{
  MP4Err err = MP4NoErr;
  u32 i, j;

  if(sample->multi_IV_count != 0 && sample->multi_IVs == NULL) BAILWITHERROR(MP4BadParamErr);
  if(sample->subsample_count != 0 && sample->subsamples == NULL) BAILWITHERROR(MP4BadParamErr);

  if(self->version == 1)
  {
    if(sample->multi_IV_count > 0xFFFF) BAILWITHERROR(MP4BadDataErr);
    if(sample->multi_IV_count != 0 && self->Per_Sample_IV_Size == 0) BAILWITHERROR(MP4BadDataErr);
    for(i = 0; i < sample->multi_IV_count; i++)
    {
      if(sample->multi_IVs[i].key_index == 0 || sample->multi_IVs[i].key_index > 0xFFFF)
        BAILWITHERROR(MP4BadDataErr);
      for(j = 0; j < i; j++)
        if(sample->multi_IVs[j].key_index == sample->multi_IVs[i].key_index)
          BAILWITHERROR(MP4BadDataErr);
    }
  }
  else if(sample->multi_IV_count != 0)
    BAILWITHERROR(MP4BadDataErr);

  if(!usesSubsamples(self) && sample->subsample_count != 0) BAILWITHERROR(MP4BadDataErr);
  if(self->version != 1 && sample->subsample_count > 0xFFFF) BAILWITHERROR(MP4BadDataErr);
  for(i = 0; i < sample->subsample_count; i++)
  {
    const MP4SencSubsample *sub = &sample->subsamples[i];
    if(sub->BytesOfClearData > 0xFFFF) BAILWITHERROR(MP4BadDataErr);
    if(sub->BytesOfClearData == 0 && sub->BytesOfProtectedData == 0) BAILWITHERROR(MP4BadDataErr);
    if(self->version == 1 && sub->key_index > 0xFFFF) BAILWITHERROR(MP4BadDataErr);
  }
bail:
  TEST_RETURN(err);

  return err;
}

static u32 sampleSize(MP4SampleEncryptionAtomPtr self, const MP4SencSample *sample)
{
  if(self->version == 1)
    return 2 + sample->multi_IV_count * (2 + self->Per_Sample_IV_Size) + 4 +
           sample->subsample_count * 8;
  return self->Per_Sample_IV_Size + (usesSubsamples(self) ? 2 + sample->subsample_count * 6 : 0);
}

static MP4Err checkAtom(MP4SampleEncryptionAtomPtr self)
{
  MP4Err err = MP4NoErr;
  u32 i;

  if(self->version > 2) BAILWITHERROR(MP4BadDataErr);
  if(!validIVSize(self->Per_Sample_IV_Size)) BAILWITHERROR(MP4BadDataErr);
  if(self->samples)
    for(i = 0; i < self->sample_count; i++)
    {
      err = checkSample(self, &self->samples[i]);
      if(err) goto bail;
    }
bail:
  TEST_RETURN(err);

  return err;
}

static void destroy(MP4AtomPtr s)
{
  MP4SampleEncryptionAtomPtr self = (MP4SampleEncryptionAtomPtr)s;
  if(self == NULL) return;
  freeSamples(self->samples, self->sample_count);
  self->samples = NULL;
  free(self->rawEntries);
  self->rawEntries = NULL;
  if(self->super) self->super->destroy(s);
}

static MP4Err serialize(struct MP4Atom *s, char *buffer)
{
  MP4Err err;
  u32 i, j, v;
  MP4SampleEncryptionAtomPtr self = (MP4SampleEncryptionAtomPtr)s;
  err                             = MP4NoErr;

  err = checkAtom(self);
  if(err) goto bail;
  self->serializedAt = buffer;
  err                = MP4SerializeCommonFullAtomFields((MP4FullAtomPtr)s, buffer);
  if(err) goto bail;
  buffer += self->bytesWritten;

  PUT32(sample_count);
  if(self->samples == NULL)
  {
    if(self->rawSize > 0)
    {
      PUTBYTES(self->rawEntries, self->rawSize);
    }
  }
  else
  {
    for(i = 0; i < self->sample_count; i++)
    {
      const MP4SencSample *sample = &self->samples[i];
      if(self->version == 1)
      {
        v = sample->multi_IV_count;
        PUT16_V(v);
        for(j = 0; j < sample->multi_IV_count; j++)
        {
          v = sample->multi_IVs[j].key_index;
          PUT16_V(v);
          PUTBYTES(sample->multi_IVs[j].IV, self->Per_Sample_IV_Size);
        }
        v = sample->subsample_count;
        PUT32_V(v);
      }
      else
      {
        PUTBYTES(sample->IV, self->Per_Sample_IV_Size);
        if(usesSubsamples(self))
        {
          v = sample->subsample_count;
          PUT16_V(v);
        }
      }
      for(j = 0; j < sample->subsample_count; j++)
      {
        if(self->version == 1)
        {
          v = sample->subsamples[j].key_index;
          PUT16_V(v);
        }
        v = sample->subsamples[j].BytesOfClearData;
        PUT16_V(v);
        v = sample->subsamples[j].BytesOfProtectedData;
        PUT32_V(v);
      }
    }
  }

  assert(self->bytesWritten == self->size);
bail:
  TEST_RETURN(err);

  return err;
}

static MP4Err calculateSize(struct MP4Atom *s)
{
  MP4Err err;
  u32 i;
  MP4SampleEncryptionAtomPtr self = (MP4SampleEncryptionAtomPtr)s;
  err                             = MP4NoErr;

  self->flags = (self->version == 0 && self->use_subsamples) ? SENC_FLAG_SUBSAMPLES : 0;
  err         = MP4CalculateFullAtomFieldSize((MP4FullAtomPtr)s);
  if(err) goto bail;
  self->size += 4; /* sample_count */
  if(self->samples == NULL) self->size += self->rawSize;
  else
    for(i = 0; i < self->sample_count; i++)
      self->size += sampleSize(self, &self->samples[i]);
bail:
  TEST_RETURN(err);

  return err;
}

static MP4Err createFromInputStream(MP4AtomPtr s, MP4AtomPtr proto, MP4InputStreamPtr inputStream)
{
  MP4Err err;
  MP4SampleEncryptionAtomPtr self = (MP4SampleEncryptionAtomPtr)s;

  err = MP4NoErr;
  if(self == NULL) BAILWITHERROR(MP4BadParamErr)
  err = self->super->createFromInputStream(s, proto, (char *)inputStream);
  if(err) goto bail;

  if(self->version > 2) BAILWITHERROR(MP4BadDataErr);
  if(self->flags & ~SENC_FLAG_SUBSAMPLES) BAILWITHERROR(MP4BadDataErr);
  if(self->version != 0 && self->flags != 0) BAILWITHERROR(MP4BadDataErr);
  self->use_subsamples = (self->flags & SENC_FLAG_SUBSAMPLES) ? 1 : 0;

  GET32(sample_count);
  if(self->size < self->bytesRead) BAILWITHERROR(MP4BadDataErr);
  self->rawSize = self->size - self->bytesRead;
  if(self->rawSize > 0)
  {
    self->rawEntries = (u8 *)calloc(1, self->rawSize);
    if(self->rawEntries == NULL) BAILWITHERROR(MP4NoMemoryErr)
    GETBYTES_V(self->rawSize, (char *)self->rawEntries);
  }

  assert(self->bytesRead == self->size);
bail:
  TEST_RETURN(err);

  return err;
}

static MP4Err addSample(MP4SampleEncryptionAtomPtr self, const MP4SencSample *sample)
{
  MP4Err err = MP4NoErr;
  MP4SencSample *grown;

  if(self->samples == NULL && (self->sample_count != 0 || self->rawSize != 0))
    BAILWITHERROR(MP4BadParamErr);
  /* geometric growth: one realloc per sample copies the whole array on allocators that cannot
     extend it in place (quadratic for millions of samples) */
  if(self->sample_count >= self->sample_capacity)
  {
    u32 newCapacity = self->sample_capacity ? self->sample_capacity + self->sample_capacity / 2 : 16;
    if(newCapacity <= self->sample_count || newCapacity > 0xffffffffu / sizeof(*grown))
      BAILWITHERROR(MP4NoMemoryErr);
    grown = (MP4SencSample *)realloc(self->samples, newCapacity * sizeof(*grown));
    if(grown == NULL) BAILWITHERROR(MP4NoMemoryErr)
    self->samples         = grown;
    self->sample_capacity = newCapacity;
  }
  self->samples[self->sample_count] = *sample;
  self->sample_count++;
bail:
  TEST_RETURN(err);

  return err;
}

typedef struct
{
  const u8 *p;
  const u8 *end;
} SencCursor;

static MP4Err readU(SencCursor *c, u32 n, u32 *out)
{
  u32 v = 0, i;
  if((u32)(c->end - c->p) < n) return MP4BadDataErr;
  for(i = 0; i < n; i++)
    v = (v << 8) | *c->p++;
  *out = v;
  return MP4NoErr;
}

static MP4Err readBytes(SencCursor *c, u32 n, u8 *out)
{
  if((u32)(c->end - c->p) < n) return MP4BadDataErr;
  if(n) memcpy(out, c->p, n);
  c->p += n;
  return MP4NoErr;
}

static MP4Err decodeSample(MP4SampleEncryptionAtomPtr self, SencCursor *c, MP4SencSample *sample)
{
  MP4Err err = MP4NoErr;
  u32 i, v, ivCount = 0, subCount = 0;

  if(self->version == 1)
  {
    err = readU(c, 2, &ivCount);
    if(err) goto bail;
    if(ivCount > (u32)(c->end - c->p) / (2 + self->Per_Sample_IV_Size))
      BAILWITHERROR(MP4BadDataErr);
    if(ivCount > 0)
    {
      sample->multi_IVs = (MP4SencMultiIV *)calloc(ivCount, sizeof(MP4SencMultiIV));
      if(sample->multi_IVs == NULL) BAILWITHERROR(MP4NoMemoryErr)
    }
    sample->multi_IV_count = ivCount;
    for(i = 0; i < ivCount; i++)
    {
      err = readU(c, 2, &sample->multi_IVs[i].key_index);
      if(err) goto bail;
      err = readBytes(c, self->Per_Sample_IV_Size, sample->multi_IVs[i].IV);
      if(err) goto bail;
    }
    err = readU(c, 4, &subCount);
  }
  else
  {
    err = readBytes(c, self->Per_Sample_IV_Size, sample->IV);
    if(err) goto bail;
    if(usesSubsamples(self)) err = readU(c, 2, &subCount);
  }
  if(err) goto bail;

  if(subCount > (u32)(c->end - c->p) / (self->version == 1 ? 8 : 6)) BAILWITHERROR(MP4BadDataErr);
  if(subCount > 0)
  {
    sample->subsamples = (MP4SencSubsample *)calloc(subCount, sizeof(MP4SencSubsample));
    if(sample->subsamples == NULL) BAILWITHERROR(MP4NoMemoryErr)
  }
  sample->subsample_count = subCount;
  for(i = 0; i < subCount; i++)
  {
    if(self->version == 1)
    {
      err = readU(c, 2, &v);
      if(err) goto bail;
      sample->subsamples[i].key_index = v;
    }
    err = readU(c, 2, &sample->subsamples[i].BytesOfClearData);
    if(err) goto bail;
    err = readU(c, 4, &sample->subsamples[i].BytesOfProtectedData);
    if(err) goto bail;
  }
bail:
  TEST_RETURN(err);

  return err;
}

static MP4Err decode(MP4SampleEncryptionAtomPtr self, u32 perSampleIVSize, u32 useSubsamples)
{
  MP4Err err = MP4NoErr;
  u32 i, minEntry;
  SencCursor c;
  MP4SencSample *samples = NULL;

  if(self->samples != NULL) BAILWITHERROR(MP4BadParamErr);
  if(!validIVSize(perSampleIVSize)) BAILWITHERROR(MP4BadParamErr);
  self->Per_Sample_IV_Size = perSampleIVSize;
  if(self->version == 2) self->use_subsamples = useSubsamples ? 1 : 0;

  minEntry = self->version == 1 ? 6 : perSampleIVSize + (usesSubsamples(self) ? 2 : 0);
  if(self->sample_count > 0)
  {
    if(minEntry == 0 || self->sample_count > self->rawSize / minEntry) BAILWITHERROR(MP4BadDataErr);
    samples = (MP4SencSample *)calloc(self->sample_count, sizeof(MP4SencSample));
    if(samples == NULL) BAILWITHERROR(MP4NoMemoryErr)
  }

  c.p   = self->rawEntries;
  c.end = self->rawEntries ? self->rawEntries + self->rawSize : NULL;
  for(i = 0; i < self->sample_count; i++)
  {
    err = decodeSample(self, &c, &samples[i]);
    if(err) goto bail;
    err = checkSample(self, &samples[i]);
    if(err) BAILWITHERROR(MP4BadDataErr);
  }
  if(c.p != c.end) BAILWITHERROR(MP4BadDataErr);

  free(self->rawEntries);
  self->rawEntries = NULL;
  self->rawSize    = 0;
  self->samples    = samples;
  self->sample_capacity = self->sample_count;
  return MP4NoErr;
bail:
  freeSamples(samples, self->sample_count);
  TEST_RETURN(err);

  return err;
}

MP4Err MP4CreateSampleEncryptionAtom(MP4SampleEncryptionAtomPtr *outAtom)
{
  MP4Err err;
  MP4SampleEncryptionAtomPtr self;

  self = (MP4SampleEncryptionAtomPtr)calloc(1, sizeof(MP4SampleEncryptionAtom));
  TESTMALLOC(self);

  err = MP4CreateFullAtom((MP4AtomPtr)self);
  if(err) goto bail;
  self->type                  = MP4SampleEncryptionAtomType;
  self->name                  = "sample encryption";
  self->createFromInputStream = (cisfunc)createFromInputStream;
  self->destroy               = destroy;
  self->calculateSize         = calculateSize;
  self->serialize             = serialize;
  self->addSample             = addSample;
  self->decode                = decode;

  *outAtom = self;
bail:
  TEST_RETURN(err);

  return err;
}
