/**
 * @file CencSampleEncryption.c
 * @brief Per-sample encryption metadata (ISO/IEC 23001-7): records it while writing, lays out
 *        senc/saiz/saio and the seig groups, and reads it back through saiz/saio.
 */

#include "MP4Movies.h"
#include "MP4Atoms.h"
#include "MP4DataHandler.h"
#include <stdlib.h>
#include <string.h>

#define SEIG MP4_FOUR_CHAR_CODE('s', 'e', 'i', 'g')
#define MAX_SUBSAMPLES_V0 0xFFFF

/* ------------------------------------------------------------------------------------------ */
/* Records                                                                                     */
/* ------------------------------------------------------------------------------------------ */

typedef struct CencRec
{
  ISOCencSampleInfo info;
  ISOCencTrackDefaults def;
} CencRec;

typedef struct CencPending
{
  CencRec *rec;
  u32 count;
  u32 cap;
  u32 scheme;
  MP4AtomPtr owner; /* the minf or traf the records belong to */
  /* tenc defaults of the last sample entry seen, so that ISOAddSampleEncryption() does not parse
     the sample entry again for every sample */
  u32 cachedIdx; /* 0: nothing cached */
  u32 cachedScheme;
  int cachedClear; /* the cached entry is not protected */
  ISOCencTrackDefaults cachedDef;
} CencPending;

static void freeInfo(ISOCencSampleInfo *info)
{
  free(info->keys);
  free(info->subsamples);
  memset(info, 0, sizeof(*info));
}

MP4_EXTERN(void) ISOFreeCencSampleInfo(ISOCencSampleInfo *info)
{
  if(info) freeInfo(info);
}

static void freePending(CencPending *p)
{
  u32 i;
  if(p == NULL) return;
  for(i = 0; i < p->count; i++)
    freeInfo(&p->rec[i].info);
  free(p->rec);
  free(p);
}

void MP4CencFreePending(MP4MediaAtomPtr mdia)
{
  if(mdia == NULL) return;
  freePending((CencPending *)mdia->cencPending);
  mdia->cencPending = NULL;
}

static int validIV(u32 n) { return n == 0 || n == 8 || n == 16; }

static MP4Err checkInfo(const ISOCencSampleInfo *info)
{
  u32 i;
  if(info == NULL) return MP4BadParamErr;
  if(info->keyCount > 0 && info->keys == NULL) return MP4BadParamErr;
  if(info->subsampleCount > 0 && info->subsamples == NULL) return MP4BadParamErr;
  if(info->isProtected > 1) return MP4BadParamErr;
  if(!info->isProtected)
    return (info->keyCount == 0 && info->subsampleCount == 0) ? MP4NoErr : MP4BadParamErr;
  if(info->keyCount == 0 || info->keyCount > 0xFFFF) return MP4BadParamErr;
  for(i = 0; i < info->keyCount; i++)
  {
    const ISOCencKeyInfo *k = &info->keys[i];
    if(!validIV(k->perSampleIVSize)) return MP4BadParamErr;
    if(k->perSampleIVSize == 0 && k->constantIVSize != 8 && k->constantIVSize != 16)
      return MP4BadParamErr;
    if(k->perSampleIVSize != 0 && k->constantIVSize != 0) return MP4BadParamErr;
  }
  for(i = 0; i < info->subsampleCount; i++)
  {
    const ISOCencSubsample *s = &info->subsamples[i];
    if(s->clearBytes > 0xFFFF) return MP4BadParamErr;
    if(s->clearBytes == 0 && s->protectedBytes == 0) return MP4BadParamErr;
    if(s->protectedBytes > 0 && (s->keyIndex == 0 || s->keyIndex > info->keyCount))
      return MP4BadParamErr;
  }
  return MP4NoErr;
}

static MP4Err copyInfo(ISOCencSampleInfo *dst, const ISOCencSampleInfo *src)
{
  memset(dst, 0, sizeof(*dst));
  dst->isProtected = src->isProtected;
  if(src->keyCount)
  {
    dst->keys = (ISOCencKeyInfo *)malloc(src->keyCount * sizeof(ISOCencKeyInfo));
    if(dst->keys == NULL) return MP4NoMemoryErr;
    memcpy(dst->keys, src->keys, src->keyCount * sizeof(ISOCencKeyInfo));
    dst->keyCount = src->keyCount;
  }
  if(src->subsampleCount)
  {
    dst->subsamples = (ISOCencSubsample *)malloc(src->subsampleCount * sizeof(ISOCencSubsample));
    if(dst->subsamples == NULL)
    {
      freeInfo(dst);
      return MP4NoMemoryErr;
    }
    memcpy(dst->subsamples, src->subsamples, src->subsampleCount * sizeof(ISOCencSubsample));
    dst->subsampleCount = src->subsampleCount;
  }
  return MP4NoErr;
}

/* The container samples are currently added to: a traf while fragmenting, else the minf. */
static MP4Err currentSampleEntryIndex(MP4MediaAtomPtr mdia, u32 *idx)
{
  if(mdia->information == NULL) return MP4BadParamErr;
  if(mdia->information->type == MP4TrackFragmentAtomType)
  {
    MP4TrackFragmentAtomPtr traf       = (MP4TrackFragmentAtomPtr)mdia->information;
    MP4TrackFragmentHeaderAtomPtr tfhd = (MP4TrackFragmentHeaderAtomPtr)traf->tfhd;
    *idx = tfhd->sample_description_index ? tfhd->sample_description_index
                                          : traf->default_sample_description_index;
    if(*idx == 0) *idx = 1;
  }
  else
  {
    MP4MediaInformationAtomPtr minf = (MP4MediaInformationAtomPtr)mdia->information;
    MP4SampleTableAtomPtr stbl      = (MP4SampleTableAtomPtr)minf->sampleTable;
    if(stbl == NULL) return MP4BadParamErr;
    *idx = stbl->getCurrentSampleEntryIndex(stbl);
    if(*idx == 0) *idx = 1;
  }
  return MP4NoErr;
}

/* Does the track have a protected sample entry (or records of one) already? */
static int trackHasProtectedEntry(MP4Media media, const CencPending *p)
{
  u32 i;
  if(p && p->scheme) return 1;
  for(i = 1; i <= 64; i++)
  {
    MP4Handle h = NULL;
    u32 orig, scheme;
    ISOCencTrackDefaults d;
    MP4Err e;
    if(MP4NewHandle(0, &h)) return 0;
    e = MP4GetMediaSampleDescription(media, i, h, NULL);
    if(e == MP4NoErr && ISOGetProtectionInfo(h, &orig, &scheme, NULL, &d) == MP4NoErr)
    {
      MP4DisposeHandle(h);
      return 1;
    }
    MP4DisposeHandle(h);
    if(e != MP4NoErr) break; /* no entry with this index */
  }
  return 0;
}

MP4_EXTERN(MP4Err) ISOAddSampleEncryption(MP4Media media, const ISOCencSampleInfo *info)
{
  MP4Err err;
  MP4MediaAtomPtr mdia = (MP4MediaAtomPtr)media;
  CencPending *p;
  MP4Handle entryH = NULL;
  ISOCencTrackDefaults def;
  u32 idx, orig, scheme;
  int clear = 0;

  if(mdia == NULL) return MP4BadParamErr;
  err = checkInfo(info);
  if(err) return err;

  p = (CencPending *)mdia->cencPending;
  if(p && p->owner != mdia->information)
  {
    /* Records of a container that was never finalized, e.g. samples skipped by the caller. */
    return MP4BadParamErr;
  }

  err = currentSampleEntryIndex(mdia, &idx);
  if(err) return err;
  if(p && p->cachedIdx == idx)
  {
    def    = p->cachedDef;
    scheme = p->cachedScheme;
    clear  = p->cachedClear;
  }
  else
  {
    err = MP4NewHandle(0, &entryH);
    if(err) return err;
    err = MP4GetMediaSampleDescription(media, idx, entryH, NULL);
    if(err) goto bail;
    err = ISOGetProtectionInfo(entryH, &orig, &scheme, NULL, &def);
    if(err == MP4NotFoundErr)
    {
      /* An unprotected entry is only allowed in a track that also has protected entries. */
      if(!trackHasProtectedEntry(media, p)) err = MP4BadParamErr;
      else
      {
        err = MP4NoErr;
        clear = 1;
        memset(&def, 0, sizeof(def));
        scheme = p ? p->scheme : 0;
      }
    }
    if(err) goto bail;
    if(p)
    {
      p->cachedIdx    = idx;
      p->cachedScheme = scheme;
      p->cachedDef    = def;
      p->cachedClear  = clear;
    }
  }
  /* The samples of an unprotected entry take part in the one record per sample rule, as clear. */
  if(clear && (info->isProtected || info->keyCount || info->subsampleCount))
    BAILWITHERROR(MP4BadParamErr);

  if(p == NULL)
  {
    p = (CencPending *)calloc(1, sizeof(*p));
    if(p == NULL) BAILWITHERROR(MP4NoMemoryErr);
    p->owner          = mdia->information;
    p->scheme         = scheme;
    p->cachedIdx      = idx;
    p->cachedScheme   = scheme;
    p->cachedDef      = def;
    p->cachedClear    = clear;
    mdia->cencPending = p;
  }
  if(p->count == p->cap)
  {
    u32 cap     = p->cap ? p->cap * 2 : 64;
    CencRec *nr = (CencRec *)realloc(p->rec, cap * sizeof(CencRec));
    if(nr == NULL) BAILWITHERROR(MP4NoMemoryErr);
    p->rec = nr;
    p->cap = cap;
  }
  if(p->scheme == 0) p->scheme = scheme;
  err = copyInfo(&p->rec[p->count].info, info);
  if(err) goto bail;
  p->rec[p->count].def = def;
  p->count++;
bail:
  if(entryH) MP4DisposeHandle(entryH);
  return err;
}

/* ------------------------------------------------------------------------------------------ */
/* Planning                                                                                    */
/* ------------------------------------------------------------------------------------------ */

typedef enum
{
  LAYOUT_V0,
  LAYOUT_V2,
  LAYOUT_V1
} Layout;

static int sameKey(const ISOCencKeyInfo *a, const ISOCencKeyInfo *b)
{
  return memcmp(a->KID, b->KID, 16) == 0 && a->perSampleIVSize == b->perSampleIVSize &&
         a->constantIVSize == b->constantIVSize &&
         memcmp(a->constantIV, b->constantIV, a->constantIVSize) == 0;
}

/* The seig entry also carries the pattern of the sample's own sample entry (a track can have
   entries with different tenc patterns), so samples only share a group when it matches too. */
static int sameGroup(const CencRec *ra, const CencRec *rb)
{
  const ISOCencSampleInfo *a = &ra->info, *b = &rb->info;
  u32 i;
  if(a->isProtected != b->isProtected || a->keyCount != b->keyCount) return 0;
  if(a->isProtected && (ra->def.cryptByteBlock != rb->def.cryptByteBlock ||
                        ra->def.skipByteBlock != rb->def.skipByteBlock))
    return 0;
  for(i = 0; i < a->keyCount; i++)
    if(!sameKey(&a->keys[i], &b->keys[i])) return 0;
  return 1;
}

static int matchesDefault(const CencRec *r)
{
  const ISOCencTrackDefaults *d = &r->def;
  const ISOCencKeyInfo *k;
  if(!r->info.isProtected) return !d->isProtected;
  if(!d->isProtected || r->info.keyCount != 1) return 0;
  k = &r->info.keys[0];
  return memcmp(k->KID, d->KID, 16) == 0 && k->perSampleIVSize == d->perSampleIVSize &&
         k->constantIVSize == d->constantIVSize &&
         memcmp(k->constantIV, d->constantIV, d->constantIVSize) == 0;
}

static u32 sampleSaiSize(Layout layout, u32 ivSize, int useSub, const ISOCencSampleInfo *s)
{
  u32 i, n;
  if(!s->isProtected && layout != LAYOUT_V0) return 0;
  if(layout == LAYOUT_V1)
  {
    n = 0;
    for(i = 0; i < s->keyCount; i++)
      if(s->keys[i].perSampleIVSize) n++;
    return 2 + n * (2 + ivSize) + 4 + 8 * s->subsampleCount;
  }
  return ivSize + (useSub ? 2 + 6 * s->subsampleCount : 0);
}

static u32 hashGroup(const CencRec *r)
{
  u32 h = 2166136261u, i, j;
  const ISOCencSampleInfo *a = &r->info;
#define HMIX(b) (h = (h ^ (u32)(b)) * 16777619u)
  HMIX(a->isProtected);
  if(a->isProtected)
  {
    HMIX(r->def.cryptByteBlock);
    HMIX(r->def.skipByteBlock);
  }
  HMIX(a->keyCount);
  for(i = 0; i < a->keyCount; i++)
  {
    for(j = 0; j < 16; j++)
      HMIX(a->keys[i].KID[j]);
    HMIX(a->keys[i].perSampleIVSize);
    HMIX(a->keys[i].constantIVSize);
    for(j = 0; j < a->keys[i].constantIVSize; j++)
      HMIX(a->keys[i].constantIV[j]);
  }
#undef HMIX
  return h;
}

static MP4Err serializeSeig(const CencRec *r, MP4Handle h, int forceMultiKey)
{
  MP4Err err;
  ISOCencGroupEntry e;
  ISOCencKeyEntry zero;
  ISOCencKeyEntry *keys = NULL;
  u32 i;
  memset(&e, 0, sizeof(e));
  memset(&zero, 0, sizeof(zero));
  e.crypt_byte_block = r->def.cryptByteBlock;
  e.skip_byte_block  = r->def.skipByteBlock;
  e.isProtected      = r->info.isProtected;
  if(!r->info.isProtected)
  {
    e.key_count = 1;
    e.keys      = &zero;
  }
  else
  {
    e.multi_key_flag = r->info.keyCount > 1 || forceMultiKey;
    e.key_count      = r->info.keyCount;
    keys             = (ISOCencKeyEntry *)calloc(r->info.keyCount, sizeof(*keys));
    if(keys == NULL) return MP4NoMemoryErr;
    for(i = 0; i < r->info.keyCount; i++)
    {
      keys[i].Per_Sample_IV_Size = r->info.keys[i].perSampleIVSize;
      memcpy(keys[i].KID, r->info.keys[i].KID, 16);
      keys[i].constant_IV_size = r->info.keys[i].constantIVSize;
      memcpy(keys[i].constant_IV, r->info.keys[i].constantIV, r->info.keys[i].constantIVSize);
    }
    e.keys = keys;
  }
  err = ISOSerializeCencGroupEntry(&e, h);
  free(keys);
  return err;
}

/* Adds a box to the traf or stbl. *taken tells whether the container owns the box afterwards, also
 * when an error is returned: a box that was not stored must be destroyed by the caller. */
static MP4Err addToContainer(MP4MediaAtomPtr mdia, MP4AtomPtr atom, int *taken)
{
  MP4Err err;
  *taken = 0;
  if(mdia->information->type == MP4TrackFragmentAtomType)
  {
    err = ((MP4TrackFragmentAtomPtr)mdia->information)
            ->addAtom((MP4TrackFragmentAtomPtr)mdia->information, atom);
    *taken = err == MP4NoErr; /* the list entry is added last, a failure stores nothing */
    return err;
  }
  /* ISO/IEC 23001-7: the senc of a flat file is a child of the trak */
  if(atom->type == MP4SampleEncryptionAtomType)
  {
    MP4TrackAtomPtr trak = (MP4TrackAtomPtr)mdia->mediaTrack;
    u32 before = 0, after = 0;
    if(trak == NULL) return MP4BadParamErr;
    MP4GetListEntryCount(trak->atomList, &before);
    err = trak->addAtom(trak, atom);
    MP4GetListEntryCount(trak->atomList, &after);
    *taken = after > before; /* addAtom() lists the box first */
    return err;
  }
  {
    MP4MediaInformationAtomPtr minf = (MP4MediaInformationAtomPtr)mdia->information;
    MP4SampleTableAtomPtr stbl      = (MP4SampleTableAtomPtr)minf->sampleTable;
    u32 before = 0, after = 0;
    /* stbl->addAtom() would list saiz and saio twice, as typed list entry and as child */
    if(atom->type == MP4SampleAuxiliaryInformationSizesAtomType)
      err = MP4AddListEntry(atom, stbl->SampleAuxiliaryInformationSizes);
    else if(atom->type == MP4SampleAuxiliaryInformationOffsetsAtomType)
      err = MP4AddListEntry(atom, stbl->SampleAuxiliaryInformationOffsets);
    else
    {
      MP4GetListEntryCount(stbl->atomList, &before);
      err = stbl->addAtom(stbl, atom);
      MP4GetListEntryCount(stbl->atomList, &after);
      *taken = after > before; /* stbl->addAtom() lists the box in atomList first */
      return err;
    }
    *taken = err == MP4NoErr;
    return err;
  }
}

static u32 containerSampleCount(MP4MediaAtomPtr mdia)
{
  u32 i, n = 0;
  if(mdia->information->type == MP4TrackFragmentAtomType)
  {
    MP4TrackFragmentAtomPtr traf = (MP4TrackFragmentAtomPtr)mdia->information;
    for(i = 0; i < traf->atomList->entryCount; i++)
    {
      MP4TrackRunAtomPtr trun;
      if(MP4GetListEntry(traf->atomList, i, (char **)&trun) == MP4NoErr && trun &&
         trun->type == MP4TrackRunAtomType)
        n += trun->samplecount;
    }
    return n;
  }
  {
    MP4SampleSizeAtomPtr stsz       = NULL;
    MP4MediaInformationAtomPtr minf = (MP4MediaInformationAtomPtr)mdia->information;
    MP4SampleTableAtomPtr stbl      = (MP4SampleTableAtomPtr)minf->sampleTable;
    stsz                            = (MP4SampleSizeAtomPtr)stbl->SampleSize;
    return stsz ? stsz->sampleCount : 0;
  }
}

/* Adds the 'saie' brand. In a fragmented movie the first ISOStartMovieFragment() has already
   serialized ftyp and moov into prepend_handle; the brand then has to be patched into that copy,
   else a saiz version 1/2 that only appears in a later fragment is never announced in ftyp. */
static MP4Err addSaieBrand(MP4PrivateMovieRecordPtr movie, ISOFileTypeAtomPtr ftyp)
{
  MP4Err err;
  u64 oldSize = 0, newSize = 0, before = 0;
  u32 total = 0;
  MP4AtomPtr ftypAtom = (MP4AtomPtr)ftyp;
  MP4Handle h         = movie->prepend_handle;
  if(h)
  {
    err = ftypAtom->calculateSize(ftypAtom);
    if(err) return err;
    oldSize = ftypAtom->size;
    if(movie->sgnt) before = movie->sgnt->size;
    err = MP4GetHandleSize(h, &total);
    if(err) return err;
    /* a caller-supplied prepend does not start with our ftyp: leave it alone */
    if(total < before + oldSize || memcmp(*h + before + 4, "ftyp", 4) != 0) h = NULL;
  }
  err = ftyp->addStandard(ftyp, MP4_FOUR_CHAR_CODE('s', 'a', 'i', 'e'));
  if(err || h == NULL) return err;
  err = ftypAtom->calculateSize(ftypAtom);
  if(err) return err;
  newSize = ftypAtom->size;
  if(newSize == oldSize) return MP4NoErr;
  err = MP4SetHandleSize(h, total + (u32)(newSize - oldSize));
  if(err) return err;
  memmove(*h + before + newSize, *h + before + oldSize, total - before - oldSize);
  return ftypAtom->serialize(ftypAtom, *h + before);
}

MP4Err MP4CencFinalizeMedia(MP4MediaAtomPtr mdia)
{
  MP4Err err = MP4NoErr;
  CencPending *p;
  u32 i, j, n, nGroups = 0, ivSize = 0, scheme;
  int multi = 0, unprot = 0, large = 0, anyMulti = 0, useSub = 0;
  u32 firstIv = 0, nIvSizes = 0, ivSeen[3], nNonzero = 0, nonzero = 0;
  Layout layout;
  u32 *groupOfRec = NULL, *groupFirst = NULL, *groupIndex = NULL, *sizes = NULL, *table = NULL;
  size_t tableSize;
  MP4SampleEncryptionAtomPtr senc                  = NULL;
  MP4SampleAuxiliaryInformationSizesAtomPtr saiz   = NULL;
  MP4SampleAuxiliaryInformationOffsetsAtomPtr saio = NULL;
  MP4Handle h                                      = NULL;
  u32 total                                        = 0;
  int typed;

  if(mdia == NULL) return MP4BadParamErr;
  p = (CencPending *)mdia->cencPending;
  if(p == NULL) return MP4NoErr;
  mdia->cencPending = NULL; /* finalize once; on failure the records are dropped */
  n                 = p->count;
  scheme            = p->scheme;
  if(p->owner != mdia->information) BAILWITHERROR(MP4BadParamErr);
  if(n == 0) goto bail;
  if(containerSampleCount(mdia) != n) BAILWITHERROR(MP4BadDataErr);

  for(i = 0; i < n; i++)
  {
    const ISOCencSampleInfo *s = &p->rec[i].info;
    if(s->keyCount > 1) anyMulti = 1;
    if(!s->isProtected) unprot = 1;
    if(s->subsampleCount > MAX_SUBSAMPLES_V0) large = 1;
    if(s->subsampleCount) useSub = 1;
    for(j = 0; j < s->keyCount; j++)
    {
      u32 v = s->keys[j].perSampleIVSize;
      if(v && v != nonzero)
      {
        if(nNonzero) BAILWITHERROR(MP4NotImplementedErr); /* one IV size per senc */
        nonzero  = v;
        nNonzero = 1;
      }
    }
    if(s->isProtected)
    {
      u32 v = s->keys[0].perSampleIVSize, k, seen = 0;
      for(k = 0; k < nIvSizes; k++)
        if(ivSeen[k] == v) seen = 1;
      if(!seen) ivSeen[nIvSizes++] = v;
      if(nIvSizes == 1) firstIv = v;
    }
  }
  multi  = anyMulti || large || nIvSizes > 1;
  layout = multi ? LAYOUT_V1 : (unprot ? LAYOUT_V2 : LAYOUT_V0);
  ivSize = multi ? nonzero : firstIv;
  typed  = layout == LAYOUT_V1;

  /* seig groups: needed when a sample differs from tenc, and for every sample if any is multi-key
   */
  groupOfRec = (u32 *)calloc(n, sizeof(u32));
  groupFirst = (u32 *)calloc(n, sizeof(u32));
  groupIndex = (u32 *)calloc(n, sizeof(u32));
  sizes      = (u32 *)calloc(n, sizeof(u32));
  if(!groupOfRec || !groupFirst || !groupIndex || !sizes) BAILWITHERROR(MP4NoMemoryErr);
  /* Finding the group of a sample is a hash lookup (a linear search over the groups made this
     step O(samples * groups)); table slots hold group number + 1. */
  for(tableSize = 16; tableSize < 2 * (size_t)n; tableSize *= 2)
    ;
  table = (u32 *)calloc(tableSize, sizeof(u32));
  if(!table) BAILWITHERROR(MP4NoMemoryErr);
  for(i = 0; i < n; i++)
  {
    u32 g;
    size_t slot;
    if(!anyMulti && matchesDefault(&p->rec[i])) continue;
    slot = hashGroup(&p->rec[i]) & (tableSize - 1);
    while(table[slot] && !sameGroup(&p->rec[groupFirst[table[slot] - 1]], &p->rec[i]))
      slot = (slot + 1) & (tableSize - 1);
    if(table[slot] == 0)
    {
      groupFirst[nGroups++] = i;
      table[slot]           = nGroups;
    }
    g             = table[slot] - 1;
    groupOfRec[i] = g + 1;
  }
  if(nGroups)
  {
    u32 g;
    err = MP4NewHandle(0, &h);
    if(err) goto bail;
    for(g = 0; g < nGroups; g++)
    {
      err = serializeSeig(&p->rec[groupFirst[g]], h, anyMulti);
      if(err) goto bail;
      err = mdia->addGroupDescription(mdia, SEIG, h, &groupIndex[g]);
      if(err) goto bail;
    }
    MP4DisposeHandle(h);
    h = NULL;
    for(i = 0; i < n;)
    {
      u32 g = groupOfRec[i], e = i;
      while(e < n && groupOfRec[e] == g)
        e++;
      if(g)
      {
        err = mdia->mapSamplestoGroup(mdia, SEIG, groupIndex[g - 1], (s32)i, e - i);
        if(err) goto bail;
      }
      i = e;
    }
  }

  /* senc entries and sizes */
  err = MP4CreateSampleEncryptionAtom(&senc);
  if(err) goto bail;
  senc->version            = layout == LAYOUT_V0 ? 0 : (layout == LAYOUT_V2 ? 2 : 1);
  senc->use_subsamples     = (layout == LAYOUT_V1) ? 1 : useSub;
  senc->Per_Sample_IV_Size = ivSize;
  for(i = 0; i < n; i++)
  {
    const ISOCencSampleInfo *s = &p->rec[i].info;
    MP4SencSample smp;
    memset(&smp, 0, sizeof(smp));
    sizes[i] = sampleSaiSize(layout, ivSize, senc->use_subsamples, s);
    total += sizes[i];
    if(!s->isProtected && layout != LAYOUT_V0) continue;
    if(layout == LAYOUT_V1)
    {
      u32 nIv = 0;
      for(j = 0; j < s->keyCount; j++)
        if(s->keys[j].perSampleIVSize) nIv++;
      smp.multi_IV_count = nIv;
      if(nIv)
      {
        u32 w         = 0;
        smp.multi_IVs = (MP4SencMultiIV *)calloc(nIv, sizeof(MP4SencMultiIV));
        if(!smp.multi_IVs) BAILWITHERROR(MP4NoMemoryErr);
        for(j = 0; j < s->keyCount; j++)
          if(s->keys[j].perSampleIVSize)
          {
            smp.multi_IVs[w].key_index = j + 1;
            memcpy(smp.multi_IVs[w].IV, s->keys[j].IV, 16);
            w++;
          }
      }
    }
    else if(ivSize)
    {
      memcpy(smp.IV, s->keys[0].IV, ivSize);
    }
    smp.subsample_count = s->subsampleCount;
    if(s->subsampleCount)
    {
      smp.subsamples = (MP4SencSubsample *)calloc(s->subsampleCount, sizeof(MP4SencSubsample));
      if(!smp.subsamples)
      {
        free(smp.multi_IVs);
        BAILWITHERROR(MP4NoMemoryErr);
      }
      for(j = 0; j < s->subsampleCount; j++)
      {
        smp.subsamples[j].BytesOfClearData     = s->subsamples[j].clearBytes;
        smp.subsamples[j].BytesOfProtectedData = s->subsamples[j].protectedBytes;
        smp.subsamples[j].key_index =
          s->subsamples[j].protectedBytes ? s->subsamples[j].keyIndex : 1;
      }
    }
    err = senc->addSample(senc, &smp);
    if(err)
    {
      free(smp.multi_IVs);
      free(smp.subsamples);
      goto bail;
    }
  }

  if(total == 0) goto bail; /* nothing to store: constant IVs and no subsamples */

  err = MP4CreateSampleAuxiliaryInformationSizesAtom(&saiz);
  if(err) goto bail;
  err = MP4CreateSampleAuxiliaryInformationOffsetsAtom(&saio);
  if(err) goto bail;
  saiz->flags = saio->flags = typed ? 1 : 0;
  saiz->aux_info_type = saio->aux_info_type = scheme;
  saiz->aux_info_type_parameter = saio->aux_info_type_parameter = typed ? 1 : 0;
  {
    int same = sizes[0] != 0;
    for(i = 1; i < n; i++)
      if(sizes[i] != sizes[0]) same = 0;
    if(same)
    {
      saiz->default_sample_info_size = sizes[0];
      saiz->sample_count             = n;
    }
    else
    {
      MP4Handle sh = NULL;
      err          = MP4NewHandle(n * sizeof(u32), &sh);
      if(err) goto bail;
      memcpy(*sh, sizes, n * sizeof(u32));
      err = saiz->addSizes((MP4AtomPtr)saiz, n, sh);
      MP4DisposeHandle(sh);
      if(err) goto bail;
    }
  }
  {
    MP4Handle one = NULL;
    err           = MP4NewHandle(sizeof(u32), &one);
    if(err) goto bail;
    *(u32 *)*one = 0;
    err          = saio->addOffsets((MP4AtomPtr)saio, 1, one);
    MP4DisposeHandle(one);
    if(err) goto bail;
  }
  saio->offsetsInSenc = 1;
  senc->saio          = (MP4AtomPtr)saio;

  /* saiz versions 1 and 2 are signalled by the 'saie' brand */
  if(saiz->requiredVersion((MP4AtomPtr)saiz) > 0 && mdia->mediaTrack)
  {
    MP4PrivateMovieRecordPtr movie = ((MP4TrackAtomPtr)mdia->mediaTrack)->moov;
    ISOFileTypeAtomPtr ftyp        = movie ? (ISOFileTypeAtomPtr)movie->ftyp : NULL;
    if(ftyp && ftyp->getStandard(ftyp, MP4_FOUR_CHAR_CODE('s', 'a', 'i', 'e')) == 0)
    {
      err = addSaieBrand(movie, ftyp);
      if(err) goto bail;
    }
  }

  {
    int taken = 0;
    /* senc->saio is a plain reference: whoever ends up owning the saio, senc must not free it */
    senc->saio = NULL;
    err        = addToContainer(mdia, (MP4AtomPtr)saiz, &taken);
    if(taken) saiz = NULL;
    if(err) goto bail;
    err = addToContainer(mdia, (MP4AtomPtr)saio, &taken);
    if(taken)
    {
      senc->saio = (MP4AtomPtr)saio;
      saio       = NULL;
    }
    if(err) goto bail;
    err = addToContainer(mdia, (MP4AtomPtr)senc, &taken);
    if(taken) senc = NULL;
  }
bail:
  if(h) MP4DisposeHandle(h);
  if(senc) ((MP4AtomPtr)senc)->destroy((MP4AtomPtr)senc);
  if(saiz) ((MP4AtomPtr)saiz)->destroy((MP4AtomPtr)saiz);
  if(saio) ((MP4AtomPtr)saio)->destroy((MP4AtomPtr)saio);
  free(groupOfRec);
  free(groupFirst);
  free(groupIndex);
  free(sizes);
  free(table);
  freePending(p);
  return err;
}

/* ------------------------------------------------------------------------------------------ */
/* Offset layout                                                                               */
/* ------------------------------------------------------------------------------------------ */

typedef struct SencRef
{
  MP4SampleEncryptionAtomPtr senc;
} SencRef;

static void collectSencFromList(MP4LinkedList list, SencRef *out, u32 *count, u32 max)
{
  u32 i, n = 0;
  if(list == NULL) return;
  MP4GetListEntryCount(list, &n);
  for(i = 0; i < n; i++)
  {
    MP4AtomPtr a;
    if(MP4GetListEntry(list, i, (char **)&a) != MP4NoErr) continue;
    if(a->type == MP4SampleEncryptionAtomType && ((MP4SampleEncryptionAtomPtr)a)->saio &&
       *count < max)
      out[(*count)++].senc = (MP4SampleEncryptionAtomPtr)a;
  }
}

static void collectTrafSenc(MP4AtomPtr traf, SencRef *out, u32 *count, u32 max)
{
  collectSencFromList(((MP4TrackFragmentAtomPtr)traf)->sencList, out, count, max);
}

static u32 collectSenc(MP4AtomPtr root, SencRef *out, u32 max)
{
  u32 i, count = 0;
  if(root->type == MP4MovieFragmentAtomType)
  {
    MP4MovieFragmentAtomPtr moof = (MP4MovieFragmentAtomPtr)root;
    for(i = 0; i < moof->atomList->entryCount; i++)
    {
      MP4AtomPtr a;
      if(MP4GetListEntry(moof->atomList, i, (char **)&a) == MP4NoErr &&
         a->type == MP4TrackFragmentAtomType)
        collectTrafSenc(a, out, &count, max);
    }
  }
  else if(root->type == MP4MovieAtomType)
  {
    MP4MovieAtomPtr moov = (MP4MovieAtomPtr)root;
    for(i = 0; i < moov->trackList->entryCount; i++)
    {
      MP4TrackAtomPtr trak;
      if(MP4GetListEntry(moov->trackList, i, (char **)&trak) == MP4NoErr && trak)
        collectSencFromList(trak->atomList, out, &count, max);
    }
  }
  return count;
}

MP4Err MP4CencLayoutOffsets(MP4AtomPtr root, u64 base, int *sizeChanged)
{
  MP4Err err = MP4NoErr;
  SencRef refs[64];
  char *scratch = NULL;
  u32 n, i;

  *sizeChanged = 0;
  n            = collectSenc(root, refs, 64);
  if(n == 0) return MP4NoErr;
  scratch = (char *)malloc(root->size ? (size_t)root->size : 1);
  if(scratch == NULL) return MP4NoMemoryErr;
  err = root->serialize(root, scratch);
  if(err) goto bail;
  for(i = 0; i < n; i++)
  {
    MP4SampleEncryptionAtomPtr senc = refs[i].senc;
    MP4SampleAuxiliaryInformationOffsetsAtomPtr saio =
      (MP4SampleAuxiliaryInformationOffsetsAtomPtr)senc->saio;
    u32 oldVersion = saio->version;
    /* the entries follow the full-box header (12 bytes) and sample_count */
    saio->additionalOffset = base + (u64)(senc->serializedAt - scratch) + 16;
    err                    = ((MP4AtomPtr)saio)->calculateSize((MP4AtomPtr)saio);
    if(err) goto bail;
    if(saio->version != oldVersion) *sizeChanged = 1;
  }
bail:
  free(scratch);
  return err;
}

/* Finalizes the pending records of every media of the movie, then lays out the offsets. */
MP4Err MP4CencPrepareWrite(MP4AtomPtr trueMoov, MP4AtomPtr root, u64 base)
{
  MP4Err err = MP4NoErr;
  u32 i;
  int changed, iter = 0;
  if(trueMoov && trueMoov->type == MP4MovieAtomType)
  {
    MP4MovieAtomPtr moov = (MP4MovieAtomPtr)trueMoov;
    for(i = 0; i < moov->trackList->entryCount; i++)
    {
      MP4TrackAtomPtr trak;
      err = MP4GetListEntry(moov->trackList, i, (char **)&trak);
      if(err) return err;
      if(trak && trak->trackMedia)
      {
        err = MP4CencFinalizeMedia((MP4MediaAtomPtr)trak->trackMedia);
        if(err) return err;
      }
    }
  }
  if(root == NULL) return MP4NoErr;
  do
  {
    err = root->calculateSize(root);
    if(err) return err;
    err = MP4CencLayoutOffsets(root, base, &changed);
    if(err) return err;
  } while(changed && ++iter < 4);
  return changed ? MP4InvalidMediaErr : MP4NoErr;
}

/* ------------------------------------------------------------------------------------------ */
/* Reading                                                                                     */
/* ------------------------------------------------------------------------------------------ */

static int isCencScheme(u32 t)
{
  return t == MP4_FOUR_CHAR_CODE('c', 'e', 'n', 'c') ||
         t == MP4_FOUR_CHAR_CODE('c', 'e', 'n', 's') ||
         t == MP4_FOUR_CHAR_CODE('c', 'b', 'c', '1') || t == MP4_FOUR_CHAR_CODE('c', 'b', 'c', 's');
}

typedef struct Cursor
{
  const u8 *p;
  const u8 *end;
} Cursor;

static MP4Err rd(Cursor *c, u32 n, u32 *out)
{
  u32 v = 0, i;
  if((u32)(c->end - c->p) < n) return MP4BadDataErr;
  for(i = 0; i < n; i++)
    v = (v << 8) | *c->p++;
  *out = v;
  return MP4NoErr;
}

static MP4Err parseSai(Cursor *c, u32 param, u32 size, ISOCencSampleInfo *out)
{
  MP4Err err;
  u32 i, v, n;
  if(param == 0)
  {
    u32 ivSize = out->keys[0].perSampleIVSize;
    if(size < ivSize) return MP4BadDataErr;
    if((u32)(c->end - c->p) < ivSize) return MP4BadDataErr;
    if(ivSize) memcpy(out->keys[0].IV, c->p, ivSize);
    c->p += ivSize;
    if(size > ivSize)
    {
      err = rd(c, 2, &n);
      if(err) return err;
      if(n > (u32)(c->end - c->p) / 6) return MP4BadDataErr;
      out->subsamples = (ISOCencSubsample *)calloc(n ? n : 1, sizeof(ISOCencSubsample));
      if(!out->subsamples) return MP4NoMemoryErr;
      out->subsampleCount = n;
      for(i = 0; i < n; i++)
      {
        out->subsamples[i].keyIndex = 1;
        err                         = rd(c, 2, &out->subsamples[i].clearBytes);
        if(err) return err;
        err = rd(c, 4, &out->subsamples[i].protectedBytes);
        if(err) return err;
      }
    }
  }
  else
  {
    err = rd(c, 2, &n);
    if(err) return err;
    for(i = 0; i < n; i++)
    {
      ISOCencKeyInfo *k;
      err = rd(c, 2, &v);
      if(err) return err;
      if(v == 0 || v > out->keyCount) return MP4BadDataErr;
      k = &out->keys[v - 1];
      if(k->perSampleIVSize == 0) return MP4BadDataErr; /* constant-IV keys are not listed */
      if((u32)(c->end - c->p) < k->perSampleIVSize) return MP4BadDataErr;
      memcpy(k->IV, c->p, k->perSampleIVSize);
      c->p += k->perSampleIVSize;
    }
    err = rd(c, 4, &n);
    if(err) return err;
    if(n > (u32)(c->end - c->p) / 8) return MP4BadDataErr;
    out->subsamples = (ISOCencSubsample *)calloc(n ? n : 1, sizeof(ISOCencSubsample));
    if(!out->subsamples) return MP4NoMemoryErr;
    out->subsampleCount = n;
    for(i = 0; i < n; i++)
    {
      err = rd(c, 2, &v);
      if(err) return err;
      if(v == 0 || v > out->keyCount) return MP4BadDataErr;
      out->subsamples[i].keyIndex = v;
      err                         = rd(c, 2, &out->subsamples[i].clearBytes);
      if(err) return err;
      err = rd(c, 4, &out->subsamples[i].protectedBytes);
      if(err) return err;
    }
  }
  return c->p == c->end ? MP4NoErr : MP4BadDataErr;
}

/* A track can mix layouts (aux_info_type_parameter 0 and 1) across fragments; each sample has its
   SAI in the pair whose size for it is not zero. */
static u32 saiSizeOf(MP4SampleAuxiliaryInformationSizesAtomPtr z, u32 sampleNumber)
{
  if(z->sample_count < sampleNumber) return 0;
  if(z->default_sample_info_size) return z->default_sample_info_size;
  return z->sample_info_sizes ? z->sample_info_sizes[sampleNumber - 1] : 0;
}

static MP4Err findSai(MP4SampleTableAtomPtr stbl, u32 scheme, u32 sampleNumber,
                      MP4SampleAuxiliaryInformationSizesAtomPtr *saizOut,
                      MP4SampleAuxiliaryInformationOffsetsAtomPtr *saioOut)
{
  u32 i;
  *saizOut = NULL;
  *saioOut = NULL;
  for(i = 0; i < stbl->SampleAuxiliaryInformationSizes->entryCount; i++)
  {
    MP4SampleAuxiliaryInformationSizesAtomPtr z;
    u32 j;
    if(MP4GetListEntry(stbl->SampleAuxiliaryInformationSizes, i, (char **)&z)) continue;
    if(z->aux_info_type_parameter > 1) continue;
    if((z->flags & 1) && z->aux_info_type != scheme && !isCencScheme(z->aux_info_type)) continue;
    for(j = 0; j < stbl->SampleAuxiliaryInformationOffsets->entryCount; j++)
    {
      MP4SampleAuxiliaryInformationOffsetsAtomPtr o;
      if(MP4GetListEntry(stbl->SampleAuxiliaryInformationOffsets, j, (char **)&o)) continue;
      if(((o->flags & 1) == (z->flags & 1)) && o->aux_info_type == z->aux_info_type &&
         o->aux_info_type_parameter == z->aux_info_type_parameter)
      {
        if(*saizOut == NULL || saiSizeOf(z, sampleNumber) != 0)
        {
          *saizOut = z;
          *saioOut = o;
        }
        if(saiSizeOf(z, sampleNumber) != 0) return MP4NoErr;
      }
    }
  }
  return *saizOut ? MP4NoErr : MP4NotFoundErr;
}

/* SAI stored in a senc box: the saio offset is a file offset into the box's entries. */
static int copyFromList(MP4LinkedList list, u64 offset, u32 size, char *dst)
{
  u32 i, n = 0;
  if(list == NULL) return 0;
  MP4GetListEntryCount(list, &n);
  for(i = 0; i < n; i++)
  {
    MP4SampleEncryptionAtomPtr senc;
    u64 start;
    if(MP4GetListEntry(list, i, (char **)&senc) != MP4NoErr ||
       senc->type != MP4SampleEncryptionAtomType || senc->rawEntries == NULL)
      continue;
    start = senc->streamOffset + 16; /* base header, version/flags and sample_count */
    if(offset >= start && offset + size <= start + senc->rawSize)
    {
      memcpy(dst, senc->rawEntries + (offset - start), size);
      return 1;
    }
  }
  return 0;
}

static int cmpSencByOffset(const void *a, const void *b)
{
  const MP4SampleEncryptionAtom *x = *(MP4SampleEncryptionAtom *const *)a;
  const MP4SampleEncryptionAtom *y = *(MP4SampleEncryptionAtom *const *)b;
  return x->streamOffset < y->streamOffset ? -1 : (x->streamOffset > y->streamOffset ? 1 : 0);
}

static u32 collectSencsFrom(MP4LinkedList list, MP4SampleEncryptionAtomPtr *out)
{
  u32 i, n = 0, count = 0;
  if(list == NULL) return 0;
  MP4GetListEntryCount(list, &count);
  for(i = 0; i < count; i++)
  {
    MP4SampleEncryptionAtomPtr senc;
    /* MP4GetListEntry() is O(i): fine here, the index is built once per movie */
    if(MP4GetListEntry(list, i, (char **)&senc) != MP4NoErr || senc->type != MP4SampleEncryptionAtomType ||
       senc->rawEntries == NULL)
      continue;
    if(out) out[n] = senc;
    n++;
  }
  return n;
}

/* The senc boxes of a merged movie (one per fragment) are looked up by file offset for every
   sample: a sorted array makes that O(log F) instead of walking linked lists (O(F^2) with
   MP4GetListEntry(), per sample). The array is built on first use; movies read from a file do not
   change afterwards. */
static int copyFromSenc(MP4SampleTableAtomPtr stbl, MP4TrackAtomPtr trak, u64 offset, u32 size,
                        char *dst)
{
  MP4SampleEncryptionAtomPtr *idx = (MP4SampleEncryptionAtomPtr *)stbl->sencIndex;
  u32 lo, hi;
  if(idx == NULL)
  {
    u32 n = (trak ? collectSencsFrom(trak->atomList, NULL) : 0) + collectSencsFrom(stbl->sencSources, NULL);
    if(n == 0) return 0;
    idx = (MP4SampleEncryptionAtomPtr *)malloc(n * sizeof(*idx));
    if(idx == NULL)
      return (trak && copyFromList(trak->atomList, offset, size, dst)) ||
             copyFromList(stbl->sencSources, offset, size, dst);
    n = trak ? collectSencsFrom(trak->atomList, idx) : 0;
    n += collectSencsFrom(stbl->sencSources, idx + n);
    qsort(idx, n, sizeof(*idx), cmpSencByOffset);
    stbl->sencIndex      = idx;
    stbl->sencIndexCount = n;
  }
  /* last box whose payload start (streamOffset + 16) is <= offset */
  lo = 0;
  hi = stbl->sencIndexCount;
  while(lo < hi)
  {
    u32 mid = lo + (hi - lo) / 2;
    if(idx[mid]->streamOffset + 16 <= offset) lo = mid + 1;
    else
      hi = mid;
  }
  while(lo > 0)
  {
    MP4SampleEncryptionAtomPtr senc = idx[lo - 1];
    u64 start                       = senc->streamOffset + 16;
    if(offset >= start && offset + size <= start + senc->rawSize)
    {
      memcpy(dst, senc->rawEntries + (offset - start), size);
      return 1;
    }
    /* boxes do not overlap: only the nearest one below offset can contain it */
    break;
  }
  return 0;
}

MP4_EXTERN(MP4Err)
ISOGetSampleEncryption(MP4Media media, u32 sampleNumber, ISOCencSampleInfo *out)
{
  MP4Err err;
  MP4MediaAtomPtr mdia = (MP4MediaAtomPtr)media;
  MP4MediaInformationAtomPtr minf;
  MP4SampleTableAtomPtr stbl;
  MP4SampleToChunkAtomPtr stsc;
  MP4SampleAuxiliaryInformationSizesAtomPtr saiz;
  MP4SampleAuxiliaryInformationOffsetsAtomPtr saio;
  MP4DataHandlerPtr dhlr;
  MP4Handle entryH = NULL, grpH = NULL, saiH = NULL;
  ISOCencTrackDefaults def;
  ISOCencGroupEntry grp;
  u32 chunk, sdIdx, first, dri, orig, scheme, gidx = 0, i, size, param;
  u64 offset;
  int haveGrp = 0;
  Cursor cur;

  if(mdia == NULL || out == NULL || sampleNumber == 0) return MP4BadParamErr;
  memset(out, 0, sizeof(*out));
  memset(&grp, 0, sizeof(grp));

  minf = (MP4MediaInformationAtomPtr)(mdia->true_minf ? mdia->true_minf : mdia->information);
  if(minf == NULL || minf->type != MP4MediaInformationAtomType) return MP4BadParamErr;
  stbl = (MP4SampleTableAtomPtr)minf->sampleTable;
  stsc = stbl ? (MP4SampleToChunkAtomPtr)stbl->SampleToChunk : NULL;
  if(stsc == NULL) return MP4InvalidMediaErr;

  err = stsc->lookupSample(stbl->SampleToChunk, sampleNumber, &chunk, &sdIdx, &first);
  if(err) return err;
  err = MP4NewHandle(0, &entryH);
  if(err) return err;
  err = MP4GetMediaSampleDescription(media, sdIdx, entryH, &dri);
  if(err) goto bail;
  err = ISOGetProtectionInfo(entryH, &orig, &scheme, NULL, &def);
  if(err == MP4NotFoundErr) /* an unprotected entry */
  {
    err = MP4NoErr;
    goto bail;
  }
  if(err) goto bail;

  /* sample group override */
  err = MP4NewHandle(0, &grpH);
  if(err) goto bail;
  if(ISOGetSampletoGroupMap(media, SEIG, sampleNumber, &gidx) != MP4NoErr) gidx = 0;
  if(gidx)
  {
    err = ISOGetGroupDescription(media, SEIG, gidx, grpH);
    if(err) goto bail;
    err = ISOParseCencGroupEntry(grpH, &grp);
    if(err) goto bail;
    haveGrp = 1;
  }

  if(haveGrp)
  {
    out->isProtected = grp.isProtected;
    if(grp.isProtected)
    {
      out->keys =
        (ISOCencKeyInfo *)calloc(grp.key_count ? grp.key_count : 1, sizeof(ISOCencKeyInfo));
      if(!out->keys) BAILWITHERROR(MP4NoMemoryErr);
      out->keyCount = grp.key_count;
      for(i = 0; i < grp.key_count; i++)
      {
        memcpy(out->keys[i].KID, grp.keys[i].KID, 16);
        out->keys[i].perSampleIVSize = grp.keys[i].Per_Sample_IV_Size;
        out->keys[i].constantIVSize  = grp.keys[i].constant_IV_size;
        memcpy(out->keys[i].constantIV, grp.keys[i].constant_IV, 16);
      }
    }
  }
  else
  {
    out->isProtected = def.isProtected;
    if(def.isProtected)
    {
      out->keys = (ISOCencKeyInfo *)calloc(1, sizeof(ISOCencKeyInfo));
      if(!out->keys) BAILWITHERROR(MP4NoMemoryErr);
      out->keyCount = 1;
      memcpy(out->keys[0].KID, def.KID, 16);
      out->keys[0].perSampleIVSize = def.perSampleIVSize;
      out->keys[0].constantIVSize  = def.constantIVSize;
      memcpy(out->keys[0].constantIV, def.constantIV, 16);
    }
  }
  if(!out->isProtected) goto bail;

  err = findSai(stbl, scheme, sampleNumber, &saiz, &saio);
  if(err == MP4NotFoundErr)
  {
    /* No SAI at all: only valid when every key uses a constant IV and there are no subsamples. */
    err = MP4NoErr;
    for(i = 0; i < out->keyCount; i++)
      if(out->keys[i].perSampleIVSize != 0) BAILWITHERROR(MP4BadDataErr);
    goto bail;
  }
  if(err) goto bail;
  param = saiz->aux_info_type_parameter;
  if(saiz->sample_count < sampleNumber) BAILWITHERROR(MP4BadDataErr);

  size = saiz->default_sample_info_size;
  if(size == 0)
  {
    if(saiz->sample_info_sizes == NULL) BAILWITHERROR(MP4BadDataErr);
    size = saiz->sample_info_sizes[sampleNumber - 1];
  }
  if(size == 0)
  {
    for(i = 0; i < out->keyCount; i++)
      if(out->keys[i].perSampleIVSize != 0) BAILWITHERROR(MP4BadDataErr);
    goto bail;
  }

  if(saio->entry_count == saiz->sample_count) offset = saio->offsets[sampleNumber - 1];
  else if(saio->entry_count == 1)
  {
    /* one contiguous run: add the sizes of the preceding samples (O(1): a product for a default
       size, else a prefix-sum table that is built once) */
    offset = saio->offsets[0];
    if(saiz->default_sample_info_size)
      offset += (u64)saiz->default_sample_info_size * (sampleNumber - 1);
    else
    {
      if(saiz->prefixSum == NULL)
      {
        u32 k;
        u64 acc = 0;
        saiz->prefixSum = (u64 *)malloc(((size_t)saiz->sample_count + 1) * sizeof(u64));
        if(saiz->prefixSum == NULL) BAILWITHERROR(MP4NoMemoryErr);
        saiz->prefixSum[0] = 0;
        for(k = 0; k < saiz->sample_count; k++)
        {
          acc += saiz->sample_info_sizes[k];
          saiz->prefixSum[k + 1] = acc;
        }
      }
      offset += saiz->prefixSum[sampleNumber - 1];
    }
  }
  else
    BAILWITHERROR(MP4BadDataErr);

  err = MP4NewHandle(size, &saiH);
  if(err) goto bail;
  if(!copyFromSenc(stbl, (MP4TrackAtomPtr)mdia->mediaTrack, offset, size, *saiH))
  {
    err = minf->openDataHandler((MP4AtomPtr)minf, dri);
    if(err) goto bail;
    dhlr = (MP4DataHandlerPtr)minf->dataHandler;
    if(dhlr == NULL) BAILWITHERROR(MP4BadParamErr);
    err = dhlr->copyData(dhlr, offset, *saiH, size);
    if(err) goto bail;
  }
  cur.p   = (const u8 *)*saiH;
  cur.end = cur.p + size;
  if(param == 0 && out->keyCount != 1) BAILWITHERROR(MP4BadDataErr);
  err = parseSai(&cur, param, size, out);
bail:
  if(haveGrp) ISOFreeCencGroupEntry(&grp);
  if(entryH) MP4DisposeHandle(entryH);
  if(grpH) MP4DisposeHandle(grpH);
  if(saiH) MP4DisposeHandle(saiH);
  if(err) freeInfo(out);
  return err;
}
