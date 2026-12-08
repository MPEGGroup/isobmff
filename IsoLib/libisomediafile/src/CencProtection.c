/**
 * @file CencProtection.c
 * @brief Protection metadata of sample entries and movie-level pssh boxes (ISO/IEC 23001-7).
 */

#include "MP4Movies.h"
#include "MP4Atoms.h"
#include <stdlib.h>
#include <string.h>

MP4Err MP4CreateMemoryInputStream(char *base, u32 size, MP4InputStreamPtr *outStream);
MP4Err sampleEntryHToAtomPtr(MP4Handle sampleEntryH, MP4AtomPtr *entryPtr, u32 defaultType);
MP4Err atomPtrToSampleEntryH(MP4Handle sampleEntryH, MP4AtomPtr entry);

#define CENC_MAX_CONSTANT_IV 16

static int isPatternScheme(u32 t)
{
  return t == MP4_FOUR_CHAR_CODE('c', 'e', 'n', 's') || t == MP4_FOUR_CHAR_CODE('c', 'b', 'c', 's');
}

static int isKnownScheme(u32 t)
{
  return t == MP4_FOUR_CHAR_CODE('c', 'e', 'n', 'c') ||
         t == MP4_FOUR_CHAR_CODE('c', 'b', 'c', '1') || isPatternScheme(t);
}

static MP4Err appendAtom(MP4Handle out, MP4AtomPtr atom)
{
  MP4Err err;
  u32 at;
  err = atom->calculateSize(atom);
  if(err) goto bail;
  err = MP4GetHandleSize(out, &at);
  if(err) goto bail;
  err = MP4SetHandleSize(out, at + (u32)atom->size);
  if(err) goto bail;
  err = atom->serialize(atom, *out + at);
bail:
  atom->destroy(atom);
  return err;
}

static MP4Err checkDefaults(u32 schemeType, const ISOCencTrackDefaults *d)
{
  if(d == NULL || d->isProtected > 1) return MP4BadParamErr;
  if(d->perSampleIVSize != 0 && d->perSampleIVSize != 8 && d->perSampleIVSize != 16)
    return MP4BadParamErr;
  if(d->cryptByteBlock > 15 || d->skipByteBlock > 15) return MP4BadParamErr;
  if(!isPatternScheme(schemeType) && (d->cryptByteBlock || d->skipByteBlock)) return MP4BadParamErr;
  if(d->isProtected && d->perSampleIVSize == 0)
  {
    if(d->constantIVSize != 8 && d->constantIVSize != 16) return MP4BadParamErr;
  }
  else if(d->constantIVSize != 0)
    return MP4BadParamErr;
  return MP4NoErr;
}

static MP4Err buildSinf(u32 origFormat, u32 schemeType, u32 schemeVersion,
                        const ISOCencTrackDefaults *d, MP4Handle payload)
{
  MP4Err err;
  MP4OriginalFormatAtomPtr frma  = NULL;
  MP4SchemeTypeAtomPtr schm      = NULL;
  MP4TrackEncryptionAtomPtr tenc = NULL;
  MP4SchemeInfoAtomPtr schi      = NULL;

  err = MP4CreateOriginalFormatAtom(&frma);
  if(err) goto bail;
  frma->original_format = origFormat;
  err                   = appendAtom(payload, (MP4AtomPtr)frma);
  if(err) goto bail;

  err = MP4CreateSchemeTypeAtom(&schm);
  if(err) goto bail;
  schm->scheme_type    = schemeType;
  schm->scheme_version = schemeVersion;
  err                  = appendAtom(payload, (MP4AtomPtr)schm);
  if(err) goto bail;

  err = MP4CreateTrackEncryptionAtom(&tenc);
  if(err) goto bail;
  tenc->version                    = isPatternScheme(schemeType) ? 1 : 0;
  tenc->default_crypt_byte_block   = d->cryptByteBlock;
  tenc->default_skip_byte_block    = d->skipByteBlock;
  tenc->default_isProtected        = d->isProtected;
  tenc->default_Per_Sample_IV_Size = d->perSampleIVSize;
  memcpy(tenc->default_KID, d->KID, 16);
  tenc->default_constant_IV_size = d->constantIVSize;
  memcpy(tenc->default_constant_IV, d->constantIV, d->constantIVSize);

  err = MP4CreateSchemeInfoAtom(&schi);
  if(err) goto bail;
  err = schi->addAtom(schi, (MP4AtomPtr)tenc);
  if(err) goto bail; /* schi did not take tenc over: it is destroyed below */
  tenc = NULL;       /* owned by schi from here on */
  err  = appendAtom(payload, (MP4AtomPtr)schi);
  schi = NULL;
bail:
  if(tenc) ((MP4AtomPtr)tenc)->destroy((MP4AtomPtr)tenc);
  if(schi) ((MP4AtomPtr)schi)->destroy((MP4AtomPtr)schi);
  return err;
}

MP4_EXTERN(MP4Err)
ISOProtectSampleEntry(MP4Handle sampleEntryH, u32 mediaType, u32 schemeType, u32 schemeVersion,
                      const ISOCencTrackDefaults *defaults)
{
  MP4Err err;
  MP4Handle sinfH                   = NULL;
  MP4GenericAtom sinf               = NULL;
  MP4VisualSampleEntryAtomPtr entry = NULL;
  u32 protectedType;

  if(sampleEntryH == NULL) return MP4BadParamErr;
  if(!isKnownScheme(schemeType)) return MP4BadParamErr;
  err = checkDefaults(schemeType, defaults);
  if(err) return err;

  if(mediaType == MP4VisualHandlerType) protectedType = MP4EncVisualSampleEntryAtomType;
  else if(mediaType == MP4AudioHandlerType)
    protectedType = MP4EncAudioSampleEntryAtomType;
  else
    return MP4BadParamErr;

  err = sampleEntryHToAtomPtr(sampleEntryH, (MP4AtomPtr *)&entry,
                              mediaType == MP4VisualHandlerType ? MP4VisualSampleEntryAtomType
                                                                : MP4AudioSampleEntryAtomType);
  if(err) goto bail;
  if(entry->type == MP4EncVisualSampleEntryAtomType ||
     entry->type == MP4EncAudioSampleEntryAtomType)
    BAILWITHERROR(MP4BadParamErr);

  err = MP4NewHandle(0, &sinfH);
  if(err) goto bail;
  err = buildSinf(entry->type, schemeType, schemeVersion, defaults, sinfH);
  if(err) goto bail;
  err = MP4NewForeignAtom(&sinf, MP4SecurityInfoAtomType, sinfH);
  if(err) goto bail;
  err = MP4AddListEntry((void *)sinf, entry->ExtensionAtomList);
  if(err)
  {
    ((MP4AtomPtr)sinf)->destroy((MP4AtomPtr)sinf);
    goto bail;
  }
  entry->type = protectedType;
  err         = atomPtrToSampleEntryH(sampleEntryH, (MP4AtomPtr)entry);
bail:
  if(sinfH) MP4DisposeHandle(sinfH);
  if(entry) ((MP4AtomPtr)entry)->destroy((MP4AtomPtr)entry);
  return err;
}

MP4_EXTERN(MP4Err)
ISOGetProtectionInfo(MP4Handle sampleEntryH, u32 *origFormat, u32 *schemeType, u32 *schemeVersion,
                     ISOCencTrackDefaults *defaults)
{
  MP4Err err;
  MP4AtomPtr entry = NULL;
  MP4SecurityInfoAtomPtr sinf;
  MP4SchemeTypeAtomPtr schm;
  MP4SchemeInfoAtomPtr schi;
  ISOCencTrackDefaults d;

  if(sampleEntryH == NULL || origFormat == NULL) return MP4BadParamErr;
  memset(&d, 0, sizeof(d));

  err = sampleEntryHToAtomPtr(sampleEntryH, &entry, MP4GenericSampleEntryAtomType);
  if(err) goto bail;
  if(entry->type != MP4EncVisualSampleEntryAtomType &&
     entry->type != MP4EncAudioSampleEntryAtomType)
    BAILWITHERROR(MP4NotFoundErr);
  sinf = (MP4SecurityInfoAtomPtr)((MP4EncBaseSampleEntryAtomPtr)entry)->SecurityInfo;
  if(sinf == NULL || sinf->MP4OriginalFormat == NULL) BAILWITHERROR(MP4NotFoundErr);

  *origFormat = ((MP4OriginalFormatAtomPtr)sinf->MP4OriginalFormat)->original_format;
  schm        = (MP4SchemeTypeAtomPtr)sinf->MP4SchemeType;
  if(schemeType) *schemeType = schm ? schm->scheme_type : 0;
  if(schemeVersion) *schemeVersion = schm ? schm->scheme_version : 0;

  if(defaults)
  {
    u32 i, n;
    MP4TrackEncryptionAtomPtr tenc = NULL;
    schi                           = (MP4SchemeInfoAtomPtr)sinf->MP4SchemeInfo;
    if(schi == NULL) BAILWITHERROR(MP4NotFoundErr);
    err = MP4GetListEntryCount(schi->atomList, &n);
    if(err) goto bail;
    for(i = 0; i < n && !tenc; i++)
    {
      MP4AtomPtr c;
      err = MP4GetListEntry(schi->atomList, i, (char **)&c);
      if(err) goto bail;
      if(c->type == MP4TrackEncryptionAtomType) tenc = (MP4TrackEncryptionAtomPtr)c;
    }
    if(tenc == NULL) BAILWITHERROR(MP4NotFoundErr);
    d.isProtected     = tenc->default_isProtected;
    d.perSampleIVSize = tenc->default_Per_Sample_IV_Size;
    d.cryptByteBlock  = tenc->default_crypt_byte_block;
    d.skipByteBlock   = tenc->default_skip_byte_block;
    memcpy(d.KID, tenc->default_KID, 16);
    d.constantIVSize = tenc->default_constant_IV_size;
    memcpy(d.constantIV, tenc->default_constant_IV, CENC_MAX_CONSTANT_IV);
    *defaults = d;
  }
bail:
  if(entry) entry->destroy(entry);
  return err;
}

MP4_EXTERN(MP4Err)
ISOAddPSSH(MP4Movie movie, const u8 systemID[16], u32 kidCount, const u8 *KIDs, MP4Handle data)
{
  MP4Err err;
  MP4ProtectionSystemSpecificHeaderAtomPtr atom = NULL;
  u32 dataSize                                  = 0;

  if(movie == NULL || systemID == NULL) return MP4BadParamErr;
  if(kidCount > 0 && KIDs == NULL) return MP4BadParamErr;
  if(data)
  {
    err = MP4GetHandleSize(data, &dataSize);
    if(err) return err;
  }
  if(kidCount > 0xFFFFFFFFu / 16) return MP4BadParamErr;

  err = MP4CreateProtectionSystemSpecificHeaderAtom(&atom);
  if(err) return err;
  atom->version   = kidCount ? 1 : 0;
  atom->KID_count = kidCount;
  memcpy(atom->SystemID, systemID, 16);
  if(kidCount)
  {
    atom->KIDs = (u8 *)malloc((size_t)kidCount * 16);
    if(atom->KIDs == NULL) BAILWITHERROR(MP4NoMemoryErr);
    memcpy(atom->KIDs, KIDs, (size_t)kidCount * 16);
  }
  if(dataSize)
  {
    atom->Data = (u8 *)malloc(dataSize);
    if(atom->Data == NULL) BAILWITHERROR(MP4NoMemoryErr);
    memcpy(atom->Data, *data, dataSize);
    atom->DataSize = dataSize;
  }
  err = MP4AddAtomToMovie(movie, (MP4GenericAtom)atom);
  if(err) goto bail;
  return MP4NoErr;
bail:
  ((MP4AtomPtr)atom)->destroy((MP4AtomPtr)atom);
  return err;
}

static MP4Err pssh(MP4Movie movie, u32 index, MP4ProtectionSystemSpecificHeaderAtomPtr *out,
                   u32 *count)
{
  u32 i, n, seen = 0;
  GETMOVIEATOM(movie);
  /* a file without 'moov' (ftyp only, or a truncated file) opens fine but has no movie atom */
  if(movieAtom == NULL) BAILWITHERROR(MP4BadDataErr)

  err = MP4GetListEntryCount(movieAtom->atomList, &n);
  if(err) goto bail;
  for(i = 0; i < n; i++)
  {
    MP4AtomPtr a;
    err = MP4GetListEntry(movieAtom->atomList, i, (char **)&a);
    if(err) goto bail;
    if(a->type != MP4ProtectionSystemSpecificHeaderAtomType) continue;
    if(out && seen == index)
    {
      *out = (MP4ProtectionSystemSpecificHeaderAtomPtr)a;
      return MP4NoErr;
    }
    seen++;
  }
  if(count) *count = seen;
  if(out) err = MP4NotFoundErr;
bail:
  return err;
}

MP4_EXTERN(MP4Err) ISOGetPSSHCount(MP4Movie movie, u32 *count)
{
  if(movie == NULL || count == NULL) return MP4BadParamErr;
  return pssh(movie, 0, NULL, count);
}

MP4_EXTERN(MP4Err)
ISOGetIndPSSH(MP4Movie movie, u32 index, u8 systemID[16], u32 *kidCount, MP4Handle kids,
              MP4Handle data)
{
  MP4Err err;
  MP4ProtectionSystemSpecificHeaderAtomPtr a = NULL;
  if(movie == NULL || systemID == NULL || kidCount == NULL) return MP4BadParamErr;
  err = pssh(movie, index, &a, NULL);
  if(err) return err;
  memcpy(systemID, a->SystemID, 16);
  *kidCount = a->KID_count;
  if(kids)
  {
    err = MP4SetHandleSize(kids, a->KID_count * 16);
    if(err) return err;
    if(a->KID_count) memcpy(*kids, a->KIDs, (size_t)a->KID_count * 16);
  }
  if(data)
  {
    err = MP4SetHandleSize(data, a->DataSize);
    if(err) return err;
    if(a->DataSize) memcpy(*data, a->Data, a->DataSize);
  }
  return MP4NoErr;
}
