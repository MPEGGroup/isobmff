/*
 This software module was originally developed by Apple Computer, Inc.
 in the course of development of MPEG-4.
 This software module is an implementation of a part of one or
 more MPEG-4 tools as specified by MPEG-4.
 ISO/IEC gives users of MPEG-4 free license to this
 software module or modifications thereof for use in hardware
 or software products claiming conformance to MPEG-4.
 Those intending to use this software module in hardware or software
 products are advised that its use may infringe existing patents.
 The original developer of this software module and his/her company,
 the subsequent editors and their companies, and ISO/IEC have no
 liability for use of this software module or modifications thereof
 in an implementation.
 Copyright is not released for non MPEG-4 conforming
 products. Apple Computer, Inc. retains full right to use the code for its own
 purpose, assign or donate the code to a third party and to
 inhibit third parties from using the code for non
 MPEG-4 conforming products.
 This copyright notice must be included in all copies or
 derivative works. Copyright (c) 1999.
 */
/*
  $Id: SampleAuxiliaryInformationSizesAtom.c,v 1.1.1.1 2014/08/08 08:10:00 armin Exp $
*/

#include "MP4Atoms.h"

#include "MP4Atoms.h"
#include <stdlib.h>
#include <string.h>

/* Versions 0, 1 and 2 store the sizes as 8, 16 and 32 bit values (14496-12, 8.7.8). */
static u32 sizeWidth(u32 version) { return 1u << version; }

static u32 requiredVersion(MP4AtomPtr s)
{
  u32 i;
  u32 maxSize                                    = 0;
  MP4SampleAuxiliaryInformationSizesAtomPtr self = (MP4SampleAuxiliaryInformationSizesAtomPtr)s;

  if(self->default_sample_info_size != 0) maxSize = self->default_sample_info_size;
  else if(self->sample_info_sizes)
    for(i = 0; i < self->sample_count; i++)
      if(self->sample_info_sizes[i] > maxSize) maxSize = self->sample_info_sizes[i];

  if(maxSize > 0xFFFF) return 2;
  if(maxSize > 0xFF) return 1;
  return 0;
}

static void destroy(MP4AtomPtr s)
{
  MP4SampleAuxiliaryInformationSizesAtomPtr self = (MP4SampleAuxiliaryInformationSizesAtomPtr)s;
  if(self == NULL) return;
  if(self->sample_info_sizes)
  {
    free(self->sample_info_sizes);
    self->sample_info_sizes = NULL;
  }
  free(self->prefixSum);
  self->prefixSum = NULL;
  if(self->super) self->super->destroy(s);
}

static MP4Err serialize(struct MP4Atom *s, char *buffer)
{
  u32 i, v;
  MP4Err err;
  MP4SampleAuxiliaryInformationSizesAtomPtr self = (MP4SampleAuxiliaryInformationSizesAtomPtr)s;
  err                                            = MP4NoErr;

  if(self->version > 2 || requiredVersion(s) > self->version) BAILWITHERROR(MP4BadParamErr);
  if(self->default_sample_info_size == 0 && self->sample_count > 0 &&
     self->sample_info_sizes == NULL)
    BAILWITHERROR(MP4BadParamErr);

  err = MP4SerializeCommonFullAtomFields((MP4FullAtomPtr)s, buffer);
  if(err) goto bail;
  buffer += self->bytesWritten;

  if(self->flags & 1)
  {
    PUT32(aux_info_type);
    PUT32(aux_info_type_parameter);
  }

  v = self->default_sample_info_size;
  if(self->version == 0)
  {
    PUT8_V(v);
  }
  else if(self->version == 1)
  {
    PUT16_V(v);
  }
  else
  {
    PUT32_V(v);
  }
  PUT32(sample_count);

  if(self->default_sample_info_size == 0)
  {
    for(i = 0; i < self->sample_count; i++)
    {
      v = self->sample_info_sizes[i];
      if(self->version == 0)
      {
        PUT8_V(v);
      }
      else if(self->version == 1)
      {
        PUT16_V(v);
      }
      else
      {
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
  u32 required;
  MP4SampleAuxiliaryInformationSizesAtomPtr self = (MP4SampleAuxiliaryInformationSizesAtomPtr)s;
  err                                            = MP4NoErr;

  /* A parsed version is kept as a floor, so unchanged boxes re-serialize identically. */
  required = requiredVersion(s);
  if(self->version < required) self->version = required;
  if(self->version > 2) BAILWITHERROR(MP4BadParamErr);

  err = MP4CalculateFullAtomFieldSize((MP4FullAtomPtr)s);
  if(err) goto bail;

  if(self->flags & 1)
  {
    self->size += 8;
  }

  self->size += sizeWidth(self->version) + 4;

  if(self->default_sample_info_size == 0)
  {
    self->size += self->sample_count * sizeWidth(self->version);
  }
bail:
  TEST_RETURN(err);

  return err;
}

static MP4Err createFromInputStream(MP4AtomPtr s, MP4AtomPtr proto, MP4InputStreamPtr inputStream)
{
  u32 i, v;
  u32 width;
  MP4Err err;
  MP4SampleAuxiliaryInformationSizesAtomPtr self = (MP4SampleAuxiliaryInformationSizesAtomPtr)s;

  err = MP4NoErr;
  if(self == NULL) BAILWITHERROR(MP4BadParamErr)
  err = self->super->createFromInputStream(s, proto, (char *)inputStream);
  if(err) goto bail;

  if(self->version > 2) BAILWITHERROR(MP4BadDataErr);
  width = sizeWidth(self->version);

  if(self->flags & 1)
  {
    GET32(aux_info_type);
    GET32(aux_info_type_parameter);
  }

  if(self->version == 0)
  {
    GET8(default_sample_info_size);
  }
  else if(self->version == 1)
  {
    GET16(default_sample_info_size);
  }
  else
  {
    GET32(default_sample_info_size);
  }
  GET32(sample_count);

  if(self->default_sample_info_size == 0)
  {
    if(self->size < self->bytesRead || self->sample_count > (self->size - self->bytesRead) / width)
      BAILWITHERROR(MP4BadDataErr);
    if(self->sample_count > 0)
    {
      self->sample_info_sizes = calloc(self->sample_count, sizeof(u32));
      if(self->sample_info_sizes == NULL) BAILWITHERROR(MP4NoMemoryErr)
    }
    for(i = 0; i < self->sample_count; i++)
    {
      if(self->version == 0)
      {
        GET8_V(v);
      }
      else if(self->version == 1)
      {
        GET16_V(v);
      }
      else
      {
        GET32_V(v);
      }
      self->sample_info_sizes[i] = v;
    }
  }

  if(self->bytesRead != self->size) BAILWITHERROR(MP4BadDataErr);
bail:
  TEST_RETURN(err);

  return err;
}

static MP4Err addSizes(MP4AtomPtr s, u32 sampleCount, MP4Handle sizesH)
{
  u32 i;
  u32 *sizes;
  u32 *grown;
  u32 sizeCount;
  u32 onlySize;
  MP4Err err;
  MP4SampleAuxiliaryInformationSizesAtomPtr self = (MP4SampleAuxiliaryInformationSizesAtomPtr)s;

  err      = MP4NoErr;
  onlySize = 0;
  free(self->prefixSum);
  self->prefixSum = NULL;

  if(self->default_sample_info_size == 0)
  {
    sizes = (u32 *)*sizesH;

    err = MP4GetHandleSize(sizesH, &sizeCount);
    if(err) goto bail;
    sizeCount /= sizeof(u32);
    if(sizeCount == 1) onlySize = *(u32 *)*sizesH;
    else if(sizeCount != sampleCount)
      BAILWITHERROR(MP4BadParamErr);

    grown = realloc(self->sample_info_sizes, (self->sample_count + sampleCount) * sizeof(u32));
    if(grown == NULL) BAILWITHERROR(MP4NoMemoryErr)
    self->sample_info_sizes = grown;

    for(i = 0; i < sampleCount; i++)
    {
      if(sizeCount == 1) self->sample_info_sizes[self->sample_count + i] = onlySize;
      else
        self->sample_info_sizes[self->sample_count + i] = sizes[i];
    }
  }

  self->sample_count += sampleCount;
bail:
  TEST_RETURN(err);

  return err;
}

static MP4Err mergeSizes(MP4AtomPtr s, MP4AtomPtr otherSaiz)
{
  u32 i;
  u32 *grown;
  MP4Err err;
  MP4SampleAuxiliaryInformationSizesAtomPtr self;
  MP4SampleAuxiliaryInformationSizesAtomPtr other;

  err = MP4NoErr;

  self  = (MP4SampleAuxiliaryInformationSizesAtomPtr)s;
  other = (MP4SampleAuxiliaryInformationSizesAtomPtr)otherSaiz;
  free(self->prefixSum);
  self->prefixSum = NULL;

  if(self->default_sample_info_size != 0)
  {
    if(other->default_sample_info_size != 0)
    {
      if(self->default_sample_info_size == other->default_sample_info_size)
      {
        self->sample_count += other->sample_count;
        goto bail;
      }
    }

    grown = realloc(self->sample_info_sizes, self->sample_count * sizeof(u32));
    if(grown == NULL && self->sample_count > 0) BAILWITHERROR(MP4NoMemoryErr)
    self->sample_info_sizes = grown;
    for(i = 0; i < self->sample_count; i++)
    {
      self->sample_info_sizes[i] = self->default_sample_info_size;
    }
    self->default_sample_info_size = 0;
  }

  grown =
    realloc(self->sample_info_sizes, (self->sample_count + other->sample_count) * sizeof(u32));
  if(grown == NULL && (self->sample_count + other->sample_count) > 0) BAILWITHERROR(MP4NoMemoryErr)
  self->sample_info_sizes = grown;
  for(i = 0; i < other->sample_count; i++)
  {
    if(other->default_sample_info_size != 0)
      self->sample_info_sizes[self->sample_count + i] = other->default_sample_info_size;
    else
      self->sample_info_sizes[self->sample_count + i] = other->sample_info_sizes[i];
  }
  self->sample_count += other->sample_count;
bail:
  TEST_RETURN(err);

  return err;
}

MP4Err
MP4CreateSampleAuxiliaryInformationSizesAtom(MP4SampleAuxiliaryInformationSizesAtomPtr *outAtom)
{
  MP4Err err;
  MP4SampleAuxiliaryInformationSizesAtomPtr self;

  self = (MP4SampleAuxiliaryInformationSizesAtomPtr)calloc(
    1, sizeof(MP4SampleAuxiliaryInformationSizesAtom));
  TESTMALLOC(self);

  err = MP4CreateFullAtom((MP4AtomPtr)self);
  if(err) goto bail;
  self->type                  = MP4SampleAuxiliaryInformationSizesAtomType;
  self->name                  = "sample auxiliary information sizes";
  self->createFromInputStream = (cisfunc)createFromInputStream;
  self->destroy               = destroy;
  self->calculateSize         = calculateSize;
  self->serialize             = serialize;
  self->mergeSizes            = mergeSizes;
  self->requiredVersion       = requiredVersion;

  self->flags        = 0;
  self->sample_count = 0;

  self->addSizes = addSizes;

  self->sample_info_sizes = NULL;

  *outAtom = self;
bail:
  TEST_RETURN(err);

  return err;
}
