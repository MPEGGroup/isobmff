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
  $Id: TrackFragmentAtom.c,v 1.1.1.1 2002/09/20 08:53:35 julien Exp $
*/

#include "MP4Atoms.h"
#include <stdlib.h>

static void destroy(MP4AtomPtr s)
{
  MP4Err err;
  MP4TrackFragmentAtomPtr self;

  self = (MP4TrackFragmentAtomPtr)s;
  if(self == NULL) BAILWITHERROR(MP4BadParamErr)
  DESTROY_ATOM_LIST_F(atomList);
  DESTROY_ATOM_LIST_F(sencList);
  DESTROY_ATOM_LIST_F(saizList);
  DESTROY_ATOM_LIST_F(saioList);
  DESTROY_ATOM_LIST_F(sampletoGroupList);
  DESTROY_ATOM_LIST_F(groupDescriptionList);
  (self->tfhd)->destroy((MP4AtomPtr)(self->tfhd));
  if(self->tfdt) (self->tfdt)->destroy((MP4AtomPtr)(self->tfdt));

  if(self->super) self->super->destroy(s);

bail:
  TEST_RETURN(err);

  return;
}

static MP4Err addAtom(MP4TrackFragmentAtomPtr self, MP4AtomPtr atom)
{
  MP4Err err;
  err = MP4NoErr;

  if(self == 0) BAILWITHERROR(MP4BadParamErr);
  switch(atom->type)
  {
  case MP4TrackFragmentHeaderAtomType:
    self->tfhd = atom;
    break;
  case MP4TrackFragmentDecodeTimeAtomType:
    self->tfdt = atom;
    break;
  case MP4SampleAuxiliaryInformationSizesAtomType:
    err = MP4AddListEntry(atom, self->saizList);
    break;
  case MP4SampleAuxiliaryInformationOffsetsAtomType:
    err = MP4AddListEntry(atom, self->saioList);
    break;
  case MP4SampleEncryptionAtomType:
    err = MP4AddListEntry(atom, self->sencList);
    break;
  case MP4TrackRunAtomType:
    err = MP4AddListEntry(atom, self->atomList);
    break;
  case MP4SampletoGroupAtomType:        /* sbgp */
  case MP4CompactSampletoGroupAtomType: /* csgp */
    err = MP4AddListEntry(atom, self->sampletoGroupList);
    break;
  case MP4SampleGroupDescriptionAtomType: /* sgpd */
    err = MP4AddListEntry(atom, self->groupDescriptionList);
    break;
    /* default: BAILWITHERROR( MP4BadDataErr ) */
  }
bail:
  TEST_RETURN(err);
  return err;
}

static MP4Err mdatMoved(struct MP4MediaInformationAtom *s, u64 mdatBase, u64 mdatEnd,
                        s32 mdatOffset)
{
  MP4Err err;
  MP4TrackFragmentAtomPtr self;
  MP4TrackFragmentHeaderAtomPtr tfhd;
  MP4ListItemPtr item;

  self = (MP4TrackFragmentAtomPtr)s;

  err = MP4NoErr;
  (void)mdatBase;
  (void)mdatEnd;

  tfhd = (MP4TrackFragmentHeaderAtomPtr)self->tfhd;
  if(tfhd == NULL) BAILWITHERROR(MP4BadParamErr)

  /* tfhd uses default-base-is-moof, so the trun data offsets are moof relative */
  if(self->samples_use_mdat == 1)
  {
    for(item = self->atomList ? self->atomList->head : NULL; item; item = item->link)
      ((MP4TrackRunAtomPtr)item->data)->data_offset += mdatOffset;
  }

bail:
  TEST_RETURN(err);
  return err;
}

static MP4Err addSampleGroups(struct MP4TrackFragmentAtom *self, u32 sampleCount)
{
  MP4Err err;
  u32 groupListSize, i;

  err = MP4GetListEntryCount(self->sampletoGroupList, &groupListSize);
  if(err) goto bail;
  for(i = 0; i < groupListSize; i++)
  {
    MP4SampletoGroupAtomPtr theGroup;
    err = MP4GetListEntry(self->sampletoGroupList, i, (char **)&theGroup);
    if(err) goto bail;
    if(theGroup)
    {
      err = theGroup->addSamples(theGroup, sampleCount);
      if(err) goto bail;
    }
  }

bail:
  TEST_RETURN(err);
  return err;
}

static MP4Err addSamples(struct MP4MediaInformationAtom *s, MP4Handle sampleH, u32 sampleCount,
                         MP4Handle durationsH, MP4Handle sizesH, MP4Handle sampleEntryH,
                         MP4Handle decodingOffsetsH, MP4Handle syncSamplesH, MP4Handle padsH)
{
  MP4Err MP4CreateTrackRunAtom(MP4TrackRunAtomPtr * outAtom);
  MP4Err err;
  MP4MediaDataAtomPtr mdat;
  MP4TrackRunAtomPtr trun;
  MP4TrackRunEntryPtr entry;
  u32 duration_count;
  u32 *durations;
  u32 size_count;
  u32 *sizes;
  u32 sync_count;
  u32 *syncs;
  u32 i;
  u32 *decodes;
  MP4TrackFragmentAtomPtr self;
  MP4TrackExtendsAtomPtr trex;

  self = (MP4TrackFragmentAtomPtr)s;

  trex = (MP4TrackExtendsAtomPtr)self->trex;

  if(sampleEntryH != NULL) BAILWITHERROR(MP4BadDataErr)

  if((self->samples_use_mdat == 0) || (self->samples_use_mdat == 1)) self->samples_use_mdat = 1;
  else
    BAILWITHERROR(MP4BadDataErr)

  mdat = self->mdat;

  err = MP4CreateTrackRunAtom(&trun);
  if(err) goto bail;
  trun->data_offset = (u32)mdat->dataSize;
  trun->samplecount = sampleCount;

  mdat->addData(mdat, sampleH);

  trun->entries = (MP4TrackRunEntryPtr)calloc(sampleCount, sizeof(MP4TrackRunEntry));
  TESTMALLOC(trun->entries)

  MP4GetHandleSize(durationsH, &duration_count);
  duration_count /= 4;

  MP4GetHandleSize(sizesH, &size_count);
  size_count /= 4;

  durations = (u32 *)*durationsH;
  sizes     = (u32 *)*sizesH;
  decodes   = NULL;
  if(decodingOffsetsH != NULL) decodes = (u32 *)*decodingOffsetsH;

  for(i = 0, entry = trun->entries; i < sampleCount; i++, entry++)
  {
    entry->sample_duration = ((i >= duration_count) ? durations[0] : durations[i]);
    trex->baseMediaDecodeTime += entry->sample_duration;

    entry->sample_size  = ((i >= size_count) ? sizes[0] : sizes[i]);
    entry->sample_flags = ((padsH == NULL) ? 0 : (((u8 *)padsH)[i]) << 17) +
                          ((syncSamplesH == NULL) ? 0 : fragment_difference_sample_flag);
    entry->sample_composition_time_offset = ((decodingOffsetsH == NULL) ? 0 : decodes[i]);
  }

  entry = trun->entries;

  if(syncSamplesH != NULL)
  {
    MP4GetHandleSize(syncSamplesH, &sync_count);
    sync_count /= 4;
    syncs = (u32 *)*syncSamplesH;
    for(i = 0; i < sync_count; i++)
    {
      entry[syncs[i] - 1].sample_flags ^= fragment_difference_sample_flag;
    }
  }

  if(self->useSignedCompositionTimeOffsets == 1) trun->version = 1;

  err = MP4AddListEntry(trun, self->atomList);
  if(err) goto bail;

  err = addSampleGroups(self, sampleCount);
  if(err) goto bail;

bail:
  TEST_RETURN(err);

  return err;
}

static MP4Err addSampleReference(struct MP4MediaInformationAtom *s, u64 dataOffset, u32 sampleCount,
                                 MP4Handle durationsH, MP4Handle sizesH, MP4Handle sampleEntryH,
                                 MP4Handle decodingOffsetsH, MP4Handle syncSamplesH,
                                 MP4Handle padsH)
{
  MP4Err MP4CreateTrackRunAtom(MP4TrackRunAtomPtr * outAtom);
  MP4Err err;

  MP4TrackRunAtomPtr trun;
  MP4TrackRunEntryPtr entry;
  u32 duration_count;
  u32 *durations;
  u32 size_count;
  u32 *sizes;
  u32 sync_count;
  u32 *syncs;
  u32 i;
  MP4TrackFragmentAtomPtr self;
  MP4TrackFragmentHeaderAtomPtr tfhd;
  MP4TrackExtendsAtomPtr trex;

  self = (MP4TrackFragmentAtomPtr)s;

  trex = (MP4TrackExtendsAtomPtr)self->trex;

  if(sampleEntryH != NULL) BAILWITHERROR(MP4BadDataErr)

  if((self->samples_use_mdat == 0) || (self->samples_use_mdat == 2)) self->samples_use_mdat = 2;
  else
    BAILWITHERROR(MP4BadDataErr)

  err = MP4CreateTrackRunAtom(&trun);
  if(err) goto bail;

  tfhd = (MP4TrackFragmentHeaderAtomPtr)self->tfhd;
  if(tfhd->base_data_offset == 0) tfhd->base_data_offset = dataOffset;

  trun->data_offset = (u32)(dataOffset - (tfhd->base_data_offset));
  trun->samplecount = sampleCount;

  trun->entries = (MP4TrackRunEntryPtr)calloc(sampleCount, sizeof(MP4TrackRunEntry));
  TESTMALLOC(trun->entries)

  MP4GetHandleSize(durationsH, &duration_count);
  duration_count /= 4;
  MP4GetHandleSize(sizesH, &size_count);
  size_count /= 4;

  durations = (u32 *)*durationsH;
  sizes     = (u32 *)*sizesH;

  for(i = 0, entry = trun->entries; i < sampleCount; i++, entry++)
  {
    entry->sample_duration = ((i >= duration_count) ? durations[0] : durations[i]);
    trex->baseMediaDecodeTime += entry->sample_duration;

    entry->sample_size  = ((i >= size_count) ? sizes[0] : sizes[i]);
    entry->sample_flags = ((padsH == NULL) ? 0 : (((u8 *)padsH)[i]) << 13) +
                          ((syncSamplesH == NULL) ? 0 : fragment_difference_sample_flag);
    entry->sample_composition_time_offset =
      ((decodingOffsetsH == NULL) ? 0 : ((u32 *)decodingOffsetsH)[i]);
  }

  entry = trun->entries;

  if(syncSamplesH != NULL)
  {
    MP4GetHandleSize(syncSamplesH, &sync_count);
    sync_count /= 4;
    syncs = (u32 *)*syncSamplesH;
    for(i = 0; i < sync_count; i++)
    {
      entry[syncs[i - 1]].sample_flags ^= fragment_difference_sample_flag;
    }
  }

  if(self->useSignedCompositionTimeOffsets == 1) trun->version = 1;

  err = MP4AddListEntry(trun, self->atomList);
  if(err) goto bail;

  err = addSampleGroups(self, sampleCount);
  if(err) goto bail;

bail:
  TEST_RETURN(err);

  return err;
}

static MP4Err addGroupDescription(MP4TrackFragmentAtomPtr self, u32 theType,
                                  MP4Handle theDescription, u32 *index)
{
  MP4Err err;
  MP4SampleGroupDescriptionAtomPtr theGroup;

  err = MP4FindGroupAtom(self->groupDescriptionList, theType, (MP4AtomPtr *)&theGroup);
  if(!theGroup)
  {
    err = MP4CreateSampleGroupDescriptionAtom(&theGroup);
    if(err) goto bail;
    theGroup->grouping_type = theType;
    err                     = addAtom(self, (MP4AtomPtr)theGroup);
    if(err) goto bail;
  }
  err = theGroup->addGroupDescription(theGroup, theDescription, index);
  if(err) goto bail;

bail:
  TEST_RETURN(err);
  return err;
}

static MP4Err getGroupDescription(MP4TrackFragmentAtomPtr self, u32 theType, u32 index,
                                  MP4Handle theDescription)
{
  MP4Err err;
  MP4SampleGroupDescriptionAtomPtr theGroup;

  err = MP4FindGroupAtom(self->groupDescriptionList, theType, (MP4AtomPtr *)&theGroup);
  if(!theGroup) BAILWITHERROR(MP4BadParamErr);
  err = theGroup->getGroupDescription(theGroup, index, theDescription);
  if(err) goto bail;

bail:
  TEST_RETURN(err);
  return err;
}

static MP4Err serialize(struct MP4Atom *s, char *buffer)
{
  MP4Err err;
  MP4TrackFragmentAtomPtr self = (MP4TrackFragmentAtomPtr)s;
  err                          = MP4NoErr;

  if(self->size > 0)
  {
    err = MP4SerializeCommonBaseAtomFields(s, buffer);
    if(err) goto bail;
    buffer += self->bytesWritten;
    SERIALIZE_ATOM(tfhd);
    SERIALIZE_ATOM(tfdt);
    SERIALIZE_ATOM_LIST(saizList);
    SERIALIZE_ATOM_LIST(saioList);
    SERIALIZE_ATOM_LIST(sencList);

    SERIALIZE_ATOM_LIST(atomList);
    SERIALIZE_ATOM_LIST(groupDescriptionList);
    SERIALIZE_ATOM_LIST(sampletoGroupList);
    assert(self->bytesWritten == self->size);
  }

bail:
  TEST_RETURN(err);
  return err;
}

static MP4Err calculateSize(struct MP4Atom *s)
{
  MP4Err err;
  MP4TrackFragmentAtomPtr self = (MP4TrackFragmentAtomPtr)s;
  MP4TrackFragmentHeaderAtomPtr tfhd;

  u32 tfhd_flags;
  u32 n;
  u32 atomListSize;

  err  = MP4NoErr;
  tfhd = (MP4TrackFragmentHeaderAtomPtr)self->tfhd;

  tfhd->default_sample_duration = 0;
  tfhd->default_sample_flags    = 0;
  tfhd->default_sample_size     = 0;
  tfhd_flags                    = tfhd_default_base_is_moof;

  if(self->atomList)
  {
    err = MP4GetListEntryCount(self->atomList, &atomListSize);
    if(err) goto bail;
  }
  else
    atomListSize = 0;

  if(atomListSize > 0)
  {
    MP4TrackRunAtomPtr a;

    /* first, calculate what defaults are suitable in this track fragment header */
    for(n = 0; n < atomListSize; n++)
    {
      err = MP4GetListEntry(self->atomList, n, (char **)&a);
      if(err) goto bail;
      if(a) a->calculateDefaults(a, tfhd, 2);
      /* first iteration gets the second flag value as the first can be special-cased */
    }

    /* then come back round and pick up the flags if not already set from second position */
    if(tfhd->default_sample_flags == 0)
    {
      for(n = 0; n < atomListSize; n++)
      {
        err = MP4GetListEntry(self->atomList, n, (char **)&a);
        if(err) goto bail;
        if(a) a->calculateDefaults(a, tfhd, 1);
        /* pick up flags from the first position */
      }
    }

    /* then see how they compare with the trex defaults */
    if(self->default_sample_description_index != tfhd->sample_description_index)
      tfhd_flags |= tfhd_sample_description_index_present;
    if(self->default_sample_duration != tfhd->default_sample_duration)
      tfhd_flags |= tfhd_default_sample_duration_present;
    if(self->default_sample_size != tfhd->default_sample_size)
      tfhd_flags |= tfhd_default_sample_size_present;
    if(self->default_sample_flags != tfhd->default_sample_flags)
      tfhd_flags |= tfhd_default_sample_flags_present;

    /* finally, tell each run to set its flags based on what we calculated */
    for(n = 0; n < atomListSize; n++)
    {
      err = MP4GetListEntry(self->atomList, n, (char **)&a);
      if(err) goto bail;
      if(a) a->setFlags(a, tfhd);
    }
    tfhd->flags = tfhd_flags;

    err = MP4CalculateBaseAtomFieldSize(s);
    if(err) goto bail;
    ADD_ATOM_SIZE(tfhd);
    ADD_ATOM_SIZE(tfdt);
    ADD_ATOM_LIST_SIZE(saizList);
    ADD_ATOM_LIST_SIZE(saioList);
    ADD_ATOM_LIST_SIZE(sencList);
    ADD_ATOM_LIST_SIZE(atomList);
    ADD_ATOM_LIST_SIZE(groupDescriptionList);
    ADD_ATOM_LIST_SIZE(sampletoGroupList);
  }
  else
    self->size = 0;

bail:
  TEST_RETURN(err);
  return err;
}

static MP4Err mergeRuns(MP4TrackFragmentAtomPtr self, MP4MediaAtomPtr mdia)
{
  MP4Err err;
  MP4TrackFragmentHeaderAtomPtr tfhd;
  MP4MediaInformationAtomPtr minf;
  MP4SampleTableAtomPtr stbl;
  u32 i, total_samples;

  err           = MP4NoErr;
  total_samples = 0;

  tfhd = (MP4TrackFragmentHeaderAtomPtr)self->tfhd;
  minf = (MP4MediaInformationAtomPtr)mdia->information;
  stbl = (MP4SampleTableAtomPtr)minf->sampleTable;

  if(self->atomList)
  {
    u32 atomListSize;
    err = MP4GetListEntryCount(self->atomList, &atomListSize);
    if(err) goto bail;
    for(i = 0; i < atomListSize; i++)
    {
      MP4TrackRunAtomPtr trun;
      err = MP4GetListEntry(self->atomList, i, (char **)&trun);
      if(err) goto bail;
      if(trun)
      {
        u32 count;
        MP4Handle durationsH;
        MP4Handle sizesH;
        MP4Handle decodingOffsetsH;
        MP4Handle syncSamplesH;
        MP4Handle padsH;
        MP4Handle depsH;
        u32 *durations;
        u32 *sizes;
        u32 *decodingOffsets;
        u32 *syncSamples;
        u8 *pads;
        u8 *deps;
        u32 havepads, havedeps;
        u32 synccount;
        u32 all_sync;
        MP4TrackRunEntryPtr entry;
        u32 flags;
        u32 j;

        havedeps  = 0;
        havepads  = 0;
        synccount = 0;
        all_sync  = 1;

        count = (trun->samplecount) * sizeof(u32);
        err   = MP4NewHandle(count, &durationsH);
        if(err) goto bail;
        err = MP4NewHandle(count, &sizesH);
        if(err) goto bail;
        err = MP4NewHandle(count, &decodingOffsetsH);
        if(err) goto bail;
        err = MP4NewHandle(count, &syncSamplesH);
        if(err) goto bail;
        count /= sizeof(u32);
        total_samples += count;

        err = MP4NewHandle(count, &padsH);
        if(err) goto bail;
        err = MP4NewHandle(count, &depsH);
        if(err) goto bail;

        flags = trun->flags;
        entry = trun->entries;
        if((flags & trun_first_sample_flags_present) != 0)
          entry->sample_flags = trun->first_sample_flags;

        durations       = (u32 *)*durationsH;
        sizes           = (u32 *)*sizesH;
        decodingOffsets = (u32 *)*decodingOffsetsH;
        syncSamples     = (u32 *)*syncSamplesH;
        pads            = (u8 *)*padsH;
        deps            = (u8 *)*depsH;

        for(j = 0; j < count; j++, entry++, durations++, sizes++, decodingOffsets++, pads++, deps++)
        {
          *durations =
            ((flags & trun_sample_duration_present) != 0 ? entry->sample_duration
                                                         : tfhd->default_sample_duration);
          *sizes           = ((flags & trun_sample_size_present) != 0 ? entry->sample_size
                                                                      : tfhd->default_sample_size);
          *decodingOffsets = entry->sample_composition_time_offset;
          if((j == 0) && ((flags & trun_first_sample_flags_present) != 0))
            entry->sample_flags = trun->first_sample_flags;
          else if((flags & trun_sample_flags_present) == 0)
            entry->sample_flags = tfhd->default_sample_flags;

          *pads = (entry->sample_flags >> 17) &
                  7; /* used to be > 13, and should be a right-shift 17 anded with 7 */
          if(*pads != 0) havepads = 1;
          *deps = (entry->sample_flags >> 20) & 0x3F;
          if(*deps != 0) havedeps = 1;

          if((entry->sample_flags & fragment_difference_sample_flag) == 0)
            syncSamples[synccount++] = j + 1;
          else
            all_sync = 0;
        }
        MP4SetHandleSize(syncSamplesH, synccount * sizeof(u32));

        if(trun->version == 1) stbl->useSignedCompositionTimeOffsets = 1;
        stbl->setDefaultSampleEntry(stbl, tfhd->sample_description_index);

        err = mdia->addSampleReference(
          mdia, tfhd->base_data_offset + trun->data_offset, count, durationsH, sizesH, NULL,
          ((flags & trun_sample_composition_times_present) != 0 ? decodingOffsetsH : NULL),
          ((all_sync == 0 || stbl->SyncSample != NULL) ? syncSamplesH : NULL),
          (havepads != 0 ? padsH : NULL));
        if(err) goto bail;

        if(havedeps)
        {
          err = mdia->setSampleDependency(mdia, (s32)count * (-1), depsH);
          if(err) goto bail;
        }

        err = MP4DisposeHandle(durationsH);
        if(err) goto bail;
        err = MP4DisposeHandle(sizesH);
        if(err) goto bail;
        err = MP4DisposeHandle(decodingOffsetsH);
        if(err) goto bail;
        err = MP4DisposeHandle(syncSamplesH);
        if(err) goto bail;
        err = MP4DisposeHandle(padsH);
        if(err) goto bail;
        err = MP4DisposeHandle(depsH);
        if(err) goto bail;
      }
    }
  }

  if(self->sampletoGroupList)
  {
    u32 groupListSize;
    err = ISOSetSamplestoGroupType((MP4Media)mdia, SAMPLE_GROUP_NORMAL);
    if(err) goto bail;
    err = MP4GetListEntryCount(self->sampletoGroupList, &groupListSize);
    if(err) goto bail;
    for(i = 0; i < groupListSize; i++)
    {
      MP4SampletoGroupAtomPtr theGroup;
      err = MP4GetListEntry(self->sampletoGroupList, i, (char **)&theGroup);
      if(err) goto bail;
      if(theGroup)
      {
        u32 j;
        for(j = 0; j < theGroup->sampleCount; j++)
        {
          s32 position;
          u32 group_description_index;
          position                = j - total_samples;
          group_description_index = (theGroup->group_index)[j];
          if(group_description_index < 0x10000)
          {
            /* mapping to global indexes */
            err = mdia->mapSamplestoGroup(mdia, theGroup->grouping_type, group_description_index,
                                          position, 1);
            if(err) goto bail;
          }
          else if(group_description_index != 0x10000)
          {
            /* mapping local indexes to corrected global indexes */
            MP4Handle descriptionEntry;
            MP4SampleGroupDescriptionAtomPtr stblGroup;
            u32 local_description_index, correct_description_index;

            local_description_index   = group_description_index - 0x10000;
            correct_description_index = 0;

            err = ISONewHandle(1, &descriptionEntry);
            if(err) goto bail;

            /* 1. get handler from the local group description using localIndex */
            err = self->getGroupDescription(self, theGroup->grouping_type, local_description_index,
                                            descriptionEntry);
            if(err) BAILWITHFREEHANDLE(descriptionEntry);

            /* 2. find the same handler with the same type in stbl */
            err = MP4FindGroupAtom(stbl->groupDescriptionList, theGroup->grouping_type,
                                   (MP4AtomPtr *)&stblGroup);
            if(err) BAILWITHFREEHANDLE(descriptionEntry);
            err = stblGroup->findGroupDescriptionIdx(stblGroup, descriptionEntry,
                                                     &correct_description_index);
            if(err) BAILWITHFREEHANDLE(descriptionEntry);

            err = mdia->mapSamplestoGroup(mdia, theGroup->grouping_type, correct_description_index,
                                          position, 1);
            ISODisposeHandle(descriptionEntry);
            if(err) goto bail;
          }
        }
      }
    }
  }

bail:
  TEST_RETURN(err);

  return err;
}

static u32 trafSampleCount(MP4TrackFragmentAtomPtr self)
{
  u32 i, n = 0;
  for(i = 0; i < self->atomList->entryCount; i++)
  {
    MP4TrackRunAtomPtr trun;
    if(MP4GetListEntry(self->atomList, i, (char **)&trun) == MP4NoErr && trun &&
       trun->type == MP4TrackRunAtomType)
      n += trun->samplecount;
  }
  return n;
}

/* A saio with one offset describes contiguous data: one offset per sample is easier to merge. */
static MP4Err expandContiguousOffsets(MP4SampleAuxiliaryInformationSizesAtomPtr saiz,
                                      MP4SampleAuxiliaryInformationOffsetsAtomPtr saio)
{
  u32 i;
  u64 *all, at;
  if(saio->entry_count != 1 || saiz->sample_count <= 1) return MP4NoErr;
  all = (u64 *)malloc(saiz->sample_count * sizeof(u64));
  if(all == NULL) return MP4NoMemoryErr;
  at = saio->offsets[0];
  for(i = 0; i < saiz->sample_count; i++)
  {
    all[i] = at;
    at +=
      saiz->default_sample_info_size ? saiz->default_sample_info_size : saiz->sample_info_sizes[i];
  }
  free(saio->offsets);
  saio->offsets     = all;
  saio->entry_count = saiz->sample_count;
  return MP4NoErr;
}

/* Appends `count` samples without auxiliary information. */
static MP4Err padSai(MP4SampleAuxiliaryInformationSizesAtomPtr saiz,
                     MP4SampleAuxiliaryInformationOffsetsAtomPtr saio, u32 count)
{
  MP4Err err;
  MP4SampleAuxiliaryInformationSizesAtomPtr zs   = NULL;
  MP4SampleAuxiliaryInformationOffsetsAtomPtr zo = NULL;
  if(count == 0) return MP4NoErr;
  err = MP4CreateSampleAuxiliaryInformationSizesAtom(&zs);
  if(err) goto bail;
  err = MP4CreateSampleAuxiliaryInformationOffsetsAtom(&zo);
  if(err) goto bail;
  zs->sample_count      = count;
  zs->sample_info_sizes = (u32 *)calloc(count, sizeof(u32));
  zo->offsets           = (u64 *)calloc(count, sizeof(u64));
  if(!zs->sample_info_sizes || !zo->offsets) BAILWITHERROR(MP4NoMemoryErr);
  zo->entry_count = count;
  err             = saiz->mergeSizes((MP4AtomPtr)saiz, (MP4AtomPtr)zs);
  if(err) goto bail;
  err = saio->mergeOffsets((MP4AtomPtr)saio, (MP4AtomPtr)zo, 0);
bail:
  if(zs) ((MP4AtomPtr)zs)->destroy((MP4AtomPtr)zs);
  if(zo) ((MP4AtomPtr)zo)->destroy((MP4AtomPtr)zo);
  return err;
}

/* True when every offset of the traf's saio points into the payload of one of the traf's senc
   boxes. Such offsets are file offsets of SAI, not offsets into an mdat: MP4Movie merging must not
   move them (and skipping them keeps merging many fragments from being O(fragments * samples)). */
static int offsetsPointIntoSenc(struct MP4TrackFragmentAtom *traf,
                                MP4SampleAuxiliaryInformationOffsetsAtomPtr saio, u64 base)
{
  u32 i, j, nSenc = 0;
  if(saio->entry_count == 0) return 1;
  if(traf->sencList == NULL || MP4GetListEntryCount(traf->sencList, &nSenc) || nSenc == 0) return 0;
  for(j = 0; j < saio->entry_count; j++)
  {
    int found = 0;
    for(i = 0; i < nSenc && !found; i++)
    {
      MP4SampleEncryptionAtomPtr senc;
      u64 start;
      if(MP4GetListEntry(traf->sencList, i, (char **)&senc)) return 0;
      start = senc->streamOffset + 16;
      found = (base + saio->offsets[j] >= start) && (base + saio->offsets[j] <= start + senc->rawSize);
    }
    if(!found) return 0;
  }
  return 1;
}

static MP4Err mergeSampleAuxiliaryInformation(struct MP4TrackFragmentAtom *self,
                                              MP4MediaAtomPtr mdia)
{
  u32 i, total, inTraf;
  MP4Err err;
  MP4TrackFragmentHeaderAtomPtr tfhd;
  MP4MediaInformationAtomPtr minf;
  MP4SampleTableAtomPtr stbl;
  MP4SampleSizeAtomPtr stsz;

  err = MP4NoErr;

  tfhd = (MP4TrackFragmentHeaderAtomPtr)self->tfhd;
  minf = (MP4MediaInformationAtomPtr)mdia->information;
  stbl = (MP4SampleTableAtomPtr)minf->sampleTable;
  stsz = (MP4SampleSizeAtomPtr)stbl->SampleSize;

  /* the samples of this fragment are already merged into the sample table */
  total  = stsz ? stsz->sampleCount : 0;
  inTraf = trafSampleCount(self);

  for(i = 0; i < self->saizList->entryCount; i++)
  {
    MP4SampleAuxiliaryInformationSizesAtomPtr saizOfTraf;
    MP4SampleAuxiliaryInformationOffsetsAtomPtr saioOfTraf;
    MP4SampleAuxiliaryInformationSizesAtomPtr saizOfStbl;
    MP4SampleAuxiliaryInformationOffsetsAtomPtr saioOfStbl;
    err = MP4GetListEntry(self->saizList, i, (char **)&saizOfTraf);
    if(err) goto bail;
    err = MP4GetListEntry(self->saioList, i, (char **)&saioOfTraf);
    if(err) goto bail;

    err = stbl->getSampleAuxiliaryInformation(
      stbl, (saizOfTraf->flags & 1), saizOfTraf->aux_info_type, saizOfTraf->aux_info_type_parameter,
      &saizOfStbl, &saioOfStbl);
    if(err) goto bail;

    if(saizOfStbl == NULL || saioOfStbl == NULL)
    {
      /* first fragment with this kind of SAI: earlier samples have none */
      err = MP4CreateSampleAuxiliaryInformationSizesAtom(&saizOfStbl);
      if(err) goto bail;
      err = MP4CreateSampleAuxiliaryInformationOffsetsAtom(&saioOfStbl);
      if(err) goto bail;
      saioOfStbl->offsetsInSenc = 1; /* until a fragment's offsets point somewhere else */
      saizOfStbl->flags = saioOfStbl->flags = saizOfTraf->flags & 1;
      saizOfStbl->aux_info_type = saioOfStbl->aux_info_type = saizOfTraf->aux_info_type;
      saizOfStbl->aux_info_type_parameter                   = saioOfStbl->aux_info_type_parameter =
        saizOfTraf->aux_info_type_parameter;
      err = stbl->addAtom(stbl, (MP4AtomPtr)saizOfStbl);
      if(err) goto bail;
      err = stbl->addAtom(stbl, (MP4AtomPtr)saioOfStbl);
      if(err) goto bail;
      err = padSai(saizOfStbl, saioOfStbl, total >= inTraf ? total - inTraf : 0);
      if(err) goto bail;
    }

    err = expandContiguousOffsets(saizOfTraf, saioOfTraf);
    if(err) goto bail;
    if(!offsetsPointIntoSenc(self, saioOfTraf, tfhd->base_data_offset)) saioOfStbl->offsetsInSenc = 0;
    err = saizOfStbl->mergeSizes((MP4AtomPtr)saizOfStbl, (MP4AtomPtr)saizOfTraf);
    if(err) goto bail;
    err = saioOfStbl->mergeOffsets((MP4AtomPtr)saioOfStbl, (MP4AtomPtr)saioOfTraf,
                                   tfhd->base_data_offset);
    if(err) goto bail;
  }

  /* kinds of SAI this fragment lacks: its samples have none */
  for(i = 0; i < stbl->SampleAuxiliaryInformationSizes->entryCount; i++)
  {
    MP4SampleAuxiliaryInformationSizesAtomPtr z;
    MP4SampleAuxiliaryInformationOffsetsAtomPtr o;
    err = MP4GetListEntry(stbl->SampleAuxiliaryInformationSizes, i, (char **)&z);
    if(err) goto bail;
    err = MP4GetListEntry(stbl->SampleAuxiliaryInformationOffsets, i, (char **)&o);
    if(err) goto bail;
    if(z->sample_count < total)
    {
      err = padSai(z, o, total - z->sample_count);
      if(err) goto bail;
    }
  }

  /* keep the senc payloads: the merged saio offsets point into them */
  while(self->sencList->entryCount > 0)
  {
    MP4AtomPtr senc;
    err = MP4GetListEntry(self->sencList, 0, (char **)&senc);
    if(err) goto bail;
    err = MP4AddListEntry(senc, stbl->sencSources);
    if(err) goto bail;
    err = MP4DeleteListEntry(self->sencList, 0);
    if(err) goto bail;
  }

bail:
  TEST_RETURN(err);

  return err;
}

static MP4Err getSampleAuxiliaryInfoFromTrackFragment(
  struct MP4TrackFragmentAtom *self, u8 isUsingAuxInfoPropertiesFlag, u32 aux_info_type,
  u32 aux_info_type_parameter, MP4SampleAuxiliaryInformationSizesAtomPtr *saizOut,
  MP4SampleAuxiliaryInformationOffsetsAtomPtr *saioOut)
{
  MP4Err err;
  u32 i;
  err = MP4NoErr;

  *saizOut = NULL;
  *saioOut = NULL;

  for(i = 0; i < self->saizList->entryCount; i++)
  {
    MP4SampleAuxiliaryInformationSizesAtomPtr saizExisting;
    MP4SampleAuxiliaryInformationOffsetsAtomPtr saioExisting;
    err = MP4GetListEntry(self->saizList, i, (char **)&saizExisting);
    err = MP4GetListEntry(self->saioList, i, (char **)&saioExisting);

    if(((saizExisting->flags & 1) == isUsingAuxInfoPropertiesFlag) &&
       (saizExisting->aux_info_type == aux_info_type) &&
       (saizExisting->aux_info_type_parameter == aux_info_type_parameter))
    {
      *saizOut = saizExisting;
    }

    if(((saioExisting->flags & 1) == isUsingAuxInfoPropertiesFlag) &&
       (saioExisting->aux_info_type == aux_info_type) &&
       (saioExisting->aux_info_type_parameter == aux_info_type_parameter))
    {
      *saioOut = saioExisting;
    }
  }

  TEST_RETURN(err);

  return err;
}
static MP4Err calculateDataEnd(MP4TrackFragmentAtomPtr self, u32 *outEnd)
{
  MP4Err err;
  MP4TrackFragmentHeaderAtomPtr tfhd;
  u32 i;
  u32 totalsize, data_begin, data_end;

  totalsize = 0;

  err = MP4NoErr;

  tfhd = (MP4TrackFragmentHeaderAtomPtr)self->tfhd;

  data_end = (u32)tfhd->base_data_offset;

  if(self->atomList)
  {
    u32 atomListSize;
    err = MP4GetListEntryCount(self->atomList, &atomListSize);
    if(err) goto bail;
    for(i = 0; i < atomListSize; i++)
    {
      MP4TrackRunAtomPtr trun;
      err = MP4GetListEntry(self->atomList, i, (char **)&trun);
      if(err) goto bail;
      if(trun)
      {
        u32 count;
        u32 j;
        MP4TrackRunEntryPtr entry;

        if(trun->flags & trun_data_offset_present)
          data_begin = (u32)(tfhd->base_data_offset + trun->data_offset);
        else
          data_begin = data_end;

        count = trun->samplecount;
        entry = trun->entries;

        if(trun->flags & trun_sample_size_present)
        {
          for(j = 0; j < count; j++, entry++)
            totalsize += entry->sample_size;
        }
        else
        {
          totalsize += (tfhd->default_sample_size) * count;
        }

        data_end = data_begin + totalsize;
      }
    }
  }
  *outEnd = data_end;

bail:
  TEST_RETURN(err);

  return err;
}

static MP4Err changeSamplestoGroupType(struct MP4MediaInformationAtom *s,
                                       sampleToGroupType_t sampleToGroupType)
{
  MP4Err err;
  u32 i, count;
  MP4TrackFragmentAtomPtr self;

  if(s == NULL) BAILWITHERROR(MP4BadParamErr);

  self = (MP4TrackFragmentAtomPtr)s;

  err = MP4GetListEntryCount(self->sampletoGroupList, &count);
  if(err) goto bail;

  for(i = 0; i < count; i++)
  {
    MP4AtomPtr desc;
    err = MP4GetListEntry(self->sampletoGroupList, i, (char **)&desc);
    if(err) goto bail;
    if(desc)
    {
      MP4SampletoGroupAtomPtr grp = (MP4SampletoGroupAtomPtr)desc;
      grp->changeSamplestoGroupType(grp, sampleToGroupType);
    }
  }

bail:
  TEST_RETURN(err);

  return err;
}

static MP4Err mapSamplestoGroup(struct MP4MediaInformationAtom *s, u32 groupType, u32 group_index,
                                s32 sample_index, u32 count, sampleToGroupType_t sampleToGroupType)
{
  MP4Err err;
  MP4TrackFragmentAtomPtr self;
  u32 fragment_sample_count, atomListSize, i;
  MP4SampletoGroupAtomPtr theGroup;

  self = (MP4TrackFragmentAtomPtr)s;

  err = MP4FindGroupAtom(self->sampletoGroupList, groupType, (MP4AtomPtr *)&theGroup);
  if(!theGroup)
  {
    err = MP4CreateSampletoGroupAtom(&theGroup, sampleToGroupType);
    if(err) goto bail;
    theGroup->groupIsInFragment = 1;
    theGroup->grouping_type     = groupType;
    err                         = addAtom(self, (MP4AtomPtr)theGroup);
    if(err) goto bail;

    fragment_sample_count = 0;
    err                   = MP4GetListEntryCount(self->atomList, &atomListSize);
    if(err) goto bail;
    for(i = 0; i < atomListSize; i++)
    {
      MP4TrackRunAtomPtr trun;
      err = MP4GetListEntry(self->atomList, i, (char **)&trun);
      if(err) goto bail;
      if(trun) fragment_sample_count += trun->samplecount;
    }

    if(fragment_sample_count > 0)
    {
      err = theGroup->addSamples(theGroup, fragment_sample_count);
    }
  }

  err = theGroup->mapSamplestoGroup(theGroup, group_index, sample_index, count);
  if(err) goto bail;

bail:
  TEST_RETURN(err);
  return err;
}

static MP4Err getSampleGroupMap(MP4TrackFragmentAtomPtr self, u32 groupType, u32 sample_number,
                                u32 *group_index)
{
  MP4Err err;
  MP4SampletoGroupAtomPtr theGroup;

  err = MP4FindGroupAtom(self->sampletoGroupList, groupType, (MP4AtomPtr *)&theGroup);
  if(theGroup)
  {
    err = theGroup->getSampleGroupMap(theGroup, sample_number, group_index);
    if(err) goto bail;
  }
  else
    BAILWITHERROR(MP4BadParamErr);

bail:
  TEST_RETURN(err);
  return err;
}

static MP4Err setSampleDependency(struct MP4MediaInformationAtom *s, s32 sample_index,
                                  MP4Handle dependencies)
{
  MP4Err err;
  MP4TrackFragmentAtomPtr self;
  u32 fragment_sample_count, atomListSize, i, j, count, dep_pos;
  s32 fragment_pos;
  u8 *dependency;

  self = (MP4TrackFragmentAtomPtr)s;

  err = MP4NoErr;

  fragment_sample_count = 0;
  err                   = MP4GetListEntryCount(self->atomList, &atomListSize);
  if(err) goto bail;
  for(i = 0; i < atomListSize; i++)
  {
    MP4TrackRunAtomPtr trun;
    err = MP4GetListEntry(self->atomList, i, (char **)&trun);
    if(err) goto bail;
    if(trun) fragment_sample_count += trun->samplecount;
  }

  if(sample_index < 0) sample_index = fragment_sample_count + sample_index;

  err = MP4GetHandleSize(dependencies, &count);
  if(err) goto bail;
  if((sample_index + count) > fragment_sample_count) BAILWITHERROR(MP4BadParamErr);

  fragment_pos = -sample_index; /* starts negative, and hits zero on the first one to do */
  dep_pos      = 0;
  dependency   = (u8 *)*dependencies;

  for(i = 0; (i < atomListSize) && (dep_pos < count); i++)
  {
    MP4TrackRunAtomPtr trun;
    err = MP4GetListEntry(self->atomList, i, (char **)&trun);
    if(err) goto bail;
    if(trun)
    {
      for(j = 0; (j < trun->samplecount) && (dep_pos < count); j++, fragment_pos++)
      {
        if((fragment_pos >= 0) && (dep_pos < count))
        {
          (trun->entries)[j].sample_flags =
            ((trun->entries)[j].sample_flags & ~(0xFF << 20)) | (dependency[dep_pos++] << 20);
        }
      }
    }
  }

bail:
  TEST_RETURN(err);

  return err;
}

static MP4Err createFromInputStream(MP4AtomPtr s, MP4AtomPtr proto, MP4InputStreamPtr inputStream)
{
  PARSE_ATOM_LIST(MP4TrackFragmentAtom)
bail:
  TEST_RETURN(err);

  return err;
}

MP4Err MP4CreateTrackFragmentAtom(MP4TrackFragmentAtomPtr *outAtom)
{
  MP4Err err;
  MP4TrackFragmentAtomPtr self;

  self = (MP4TrackFragmentAtomPtr)calloc(1, sizeof(MP4TrackFragmentAtom));
  TESTMALLOC(self)

  err = MP4CreateBaseAtom((MP4AtomPtr)self);
  if(err) goto bail;
  self->type                  = MP4TrackFragmentAtomType;
  self->name                  = "track fragment";
  self->createFromInputStream = (cisfunc)createFromInputStream;
  self->destroy               = destroy;
  err                         = MP4MakeLinkedList(&self->atomList);
  if(err) goto bail;
  err = MP4MakeLinkedList(&self->sampletoGroupList);
  if(err) goto bail;
  err = MP4MakeLinkedList(&self->groupDescriptionList);
  if(err) goto bail;
  self->calculateSize      = calculateSize;
  self->serialize          = serialize;
  self->mdatMoved          = mdatMoved;
  self->addSamples         = addSamples;
  self->addSampleReference = addSampleReference;
  self->mergeRuns          = mergeRuns;
  self->calculateDataEnd   = calculateDataEnd;

  self->addGroupDescription      = addGroupDescription;
  self->changeSamplestoGroupType = changeSamplestoGroupType;
  self->mapSamplestoGroup        = mapSamplestoGroup;
  self->getSampleGroupMap        = getSampleGroupMap;
  self->getGroupDescription      = getGroupDescription;

  self->setSampleDependency = setSampleDependency;

  self->useSignedCompositionTimeOffsets         = 0;
  self->addAtom                                 = addAtom;
  self->mergeSampleAuxiliaryInformation         = mergeSampleAuxiliaryInformation;
  self->getSampleAuxiliaryInfoFromTrackFragment = getSampleAuxiliaryInfoFromTrackFragment;

  err = MP4MakeLinkedList(&self->sencList);
  if(err) goto bail;
  err = MP4MakeLinkedList(&self->saizList);
  if(err) goto bail;
  err = MP4MakeLinkedList(&self->saioList);
  if(err) goto bail;

  *outAtom = self;
bail:
  TEST_RETURN(err);
  return err;
}
