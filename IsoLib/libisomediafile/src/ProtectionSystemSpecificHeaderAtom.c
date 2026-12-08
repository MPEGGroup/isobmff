/**
 * @file ProtectionSystemSpecificHeaderAtom.c
 * @brief Implements functions for reading and writing ProtectionSystemSpecificHeaderBox ('pssh')
 * instances, ISO/IEC 23001-7 (CENC) 8.1.
 */

#include "MP4Atoms.h"
#include <stdlib.h>
#include <string.h>

#define PSSH_ID_SIZE 16

static MP4Err checkFields(MP4ProtectionSystemSpecificHeaderAtomPtr self)
{
  MP4Err err = MP4NoErr;

  if(self->version > 1) BAILWITHERROR(MP4BadDataErr);
  if(self->version == 0 && self->KID_count != 0) BAILWITHERROR(MP4BadDataErr);
  if(self->KID_count != 0 && self->KIDs == NULL) BAILWITHERROR(MP4BadParamErr);
  if(self->DataSize != 0 && self->Data == NULL) BAILWITHERROR(MP4BadParamErr);
bail:
  TEST_RETURN(err);

  return err;
}

static void destroy(MP4AtomPtr s)
{
  MP4ProtectionSystemSpecificHeaderAtomPtr self = (MP4ProtectionSystemSpecificHeaderAtomPtr)s;
  if(self == NULL) return;
  if(self->KIDs)
  {
    free(self->KIDs);
    self->KIDs = NULL;
  }
  if(self->Data)
  {
    free(self->Data);
    self->Data = NULL;
  }
  if(self->super) self->super->destroy(s);
}

static MP4Err serialize(struct MP4Atom *s, char *buffer)
{
  MP4Err err;
  MP4ProtectionSystemSpecificHeaderAtomPtr self = (MP4ProtectionSystemSpecificHeaderAtomPtr)s;
  err                                           = MP4NoErr;

  err = checkFields(self);
  if(err) goto bail;
  err = MP4SerializeCommonFullAtomFields((MP4FullAtomPtr)s, buffer);
  if(err) goto bail;
  buffer += self->bytesWritten;

  PUTBYTES(self->SystemID, PSSH_ID_SIZE);
  if(self->version > 0)
  {
    PUT32(KID_count);
    if(self->KID_count > 0)
    {
      PUTBYTES(self->KIDs, self->KID_count * PSSH_ID_SIZE);
    }
  }
  PUT32(DataSize);
  if(self->DataSize > 0)
  {
    PUTBYTES(self->Data, self->DataSize);
  }

  assert(self->bytesWritten == self->size);
bail:
  TEST_RETURN(err);

  return err;
}

static MP4Err calculateSize(struct MP4Atom *s)
{
  MP4Err err;
  MP4ProtectionSystemSpecificHeaderAtomPtr self = (MP4ProtectionSystemSpecificHeaderAtomPtr)s;
  err                                           = MP4NoErr;

  err = MP4CalculateFullAtomFieldSize((MP4FullAtomPtr)s);
  if(err) goto bail;
  self->size += PSSH_ID_SIZE;
  if(self->version > 0) self->size += 4 + self->KID_count * PSSH_ID_SIZE;
  self->size += 4 + self->DataSize;
bail:
  TEST_RETURN(err);

  return err;
}

static MP4Err createFromInputStream(MP4AtomPtr s, MP4AtomPtr proto, MP4InputStreamPtr inputStream)
{
  MP4Err err;
  MP4ProtectionSystemSpecificHeaderAtomPtr self = (MP4ProtectionSystemSpecificHeaderAtomPtr)s;

  err = MP4NoErr;
  if(self == NULL) BAILWITHERROR(MP4BadParamErr)
  err = self->super->createFromInputStream(s, proto, (char *)inputStream);
  if(err) goto bail;

  if(self->version > 1) BAILWITHERROR(MP4BadDataErr);
  GETBYTES_V(PSSH_ID_SIZE, (char *)self->SystemID);
  if(self->version > 0)
  {
    GET32(KID_count);
    if(self->KID_count > (self->size - self->bytesRead) / PSSH_ID_SIZE)
      BAILWITHERROR(MP4BadDataErr);
    if(self->KID_count > 0)
    {
      self->KIDs = (u8 *)calloc(self->KID_count, PSSH_ID_SIZE);
      if(self->KIDs == NULL) BAILWITHERROR(MP4NoMemoryErr)
      GETBYTES_V(self->KID_count * PSSH_ID_SIZE, (char *)self->KIDs);
    }
  }
  GET32(DataSize);
  if(self->DataSize != self->size - self->bytesRead) BAILWITHERROR(MP4BadDataErr);
  if(self->DataSize > 0)
  {
    self->Data = (u8 *)calloc(1, self->DataSize);
    if(self->Data == NULL) BAILWITHERROR(MP4NoMemoryErr)
    GETBYTES_V(self->DataSize, (char *)self->Data);
  }

  assert(self->bytesRead == self->size);
bail:
  TEST_RETURN(err);

  return err;
}

MP4Err
MP4CreateProtectionSystemSpecificHeaderAtom(MP4ProtectionSystemSpecificHeaderAtomPtr *outAtom)
{
  MP4Err err;
  MP4ProtectionSystemSpecificHeaderAtomPtr self;

  self = (MP4ProtectionSystemSpecificHeaderAtomPtr)calloc(
    1, sizeof(MP4ProtectionSystemSpecificHeaderAtom));
  TESTMALLOC(self);

  err = MP4CreateFullAtom((MP4AtomPtr)self);
  if(err) goto bail;
  self->type                  = MP4ProtectionSystemSpecificHeaderAtomType;
  self->name                  = "protection system specific header";
  self->createFromInputStream = (cisfunc)createFromInputStream;
  self->destroy               = destroy;
  self->calculateSize         = calculateSize;
  self->serialize             = serialize;

  *outAtom = self;
bail:
  TEST_RETURN(err);

  return err;
}
