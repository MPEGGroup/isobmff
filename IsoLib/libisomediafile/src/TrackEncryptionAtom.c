/**
 * @file TrackEncryptionAtom.c
 * @brief Implements functions for reading and writing TrackEncryptionBox ('tenc') instances,
 * ISO/IEC 23001-7 (CENC) 8.2.
 */

#include "MP4Atoms.h"
#include <stdlib.h>
#include <string.h>

#define TENC_KID_SIZE 16
#define TENC_MAX_CONSTANT_IV_SIZE 16

static MP4Err checkFields(MP4TrackEncryptionAtomPtr self)
{
  MP4Err err = MP4NoErr;

  if(self->version == 0 && (self->default_crypt_byte_block || self->default_skip_byte_block))
    BAILWITHERROR(MP4BadDataErr);
  if(self->default_crypt_byte_block > 15 || self->default_skip_byte_block > 15)
    BAILWITHERROR(MP4BadDataErr);
  if(self->default_isProtected > 1) BAILWITHERROR(MP4BadDataErr);
  if(self->default_Per_Sample_IV_Size != 0 && self->default_Per_Sample_IV_Size != 8 &&
     self->default_Per_Sample_IV_Size != 16)
    BAILWITHERROR(MP4BadDataErr);
  if(self->default_isProtected == 1 && self->default_Per_Sample_IV_Size == 0)
  {
    if(self->default_constant_IV_size != 8 && self->default_constant_IV_size != 16)
      BAILWITHERROR(MP4BadDataErr);
  }
  else if(self->default_constant_IV_size != 0)
    BAILWITHERROR(MP4BadDataErr);
bail:
  TEST_RETURN(err);

  return err;
}

static void destroy(MP4AtomPtr s)
{
  MP4TrackEncryptionAtomPtr self = (MP4TrackEncryptionAtomPtr)s;
  if(self == NULL) return;
  if(self->super) self->super->destroy(s);
}

static MP4Err serialize(struct MP4Atom *s, char *buffer)
{
  MP4Err err;
  u32 patternByte;
  MP4TrackEncryptionAtomPtr self = (MP4TrackEncryptionAtomPtr)s;
  err                            = MP4NoErr;

  err = checkFields(self);
  if(err) goto bail;
  err = MP4SerializeCommonFullAtomFields((MP4FullAtomPtr)s, buffer);
  if(err) goto bail;
  buffer += self->bytesWritten;

  PUT8_V(0); /* reserved */
  patternByte = (self->default_crypt_byte_block << 4) | self->default_skip_byte_block;
  PUT8_V(patternByte); /* reserved (version 0) or crypt/skip pattern */
  PUT8(default_isProtected);
  PUT8(default_Per_Sample_IV_Size);
  PUTBYTES(self->default_KID, TENC_KID_SIZE);
  if(self->default_isProtected == 1 && self->default_Per_Sample_IV_Size == 0)
  {
    PUT8(default_constant_IV_size);
    PUTBYTES(self->default_constant_IV, self->default_constant_IV_size);
  }

  assert(self->bytesWritten == self->size);
bail:
  TEST_RETURN(err);

  return err;
}

static MP4Err calculateSize(struct MP4Atom *s)
{
  MP4Err err;
  MP4TrackEncryptionAtomPtr self = (MP4TrackEncryptionAtomPtr)s;
  err                            = MP4NoErr;

  err = MP4CalculateFullAtomFieldSize((MP4FullAtomPtr)s);
  if(err) goto bail;
  self->size += 4 + TENC_KID_SIZE; /* reserved, pattern, isProtected, IV size, KID */
  if(self->default_isProtected == 1 && self->default_Per_Sample_IV_Size == 0)
    self->size += 1 + self->default_constant_IV_size;
bail:
  TEST_RETURN(err);

  return err;
}

static MP4Err createFromInputStream(MP4AtomPtr s, MP4AtomPtr proto, MP4InputStreamPtr inputStream)
{
  MP4Err err;
  u32 reserved;
  MP4TrackEncryptionAtomPtr self = (MP4TrackEncryptionAtomPtr)s;

  err = MP4NoErr;
  if(self == NULL) BAILWITHERROR(MP4BadParamErr)
  err = self->super->createFromInputStream(s, proto, (char *)inputStream);
  if(err) goto bail;

  GET8_V(reserved);
  GET8_V(reserved); /* version 0: reserved; later versions: crypt/skip pattern */
  if(self->version == 0)
  {
    if(reserved != 0) BAILWITHERROR(MP4BadDataErr);
  }
  else
  {
    self->default_crypt_byte_block = reserved >> 4;
    self->default_skip_byte_block  = reserved & 0xF;
  }
  GET8(default_isProtected);
  GET8(default_Per_Sample_IV_Size);
  GETBYTES_V(TENC_KID_SIZE, (char *)self->default_KID);
  if(self->default_isProtected == 1 && self->default_Per_Sample_IV_Size == 0)
  {
    GET8(default_constant_IV_size);
    if(self->default_constant_IV_size != 8 && self->default_constant_IV_size != 16)
      BAILWITHERROR(MP4BadDataErr);
    GETBYTES_V(self->default_constant_IV_size, (char *)self->default_constant_IV);
  }
  err = checkFields(self);
  if(err) goto bail;

  if(self->bytesRead != self->size) BAILWITHERROR(MP4BadDataErr);
bail:
  TEST_RETURN(err);

  return err;
}

MP4Err MP4CreateTrackEncryptionAtom(MP4TrackEncryptionAtomPtr *outAtom)
{
  MP4Err err;
  MP4TrackEncryptionAtomPtr self;

  self = (MP4TrackEncryptionAtomPtr)calloc(1, sizeof(MP4TrackEncryptionAtom));
  TESTMALLOC(self);

  err = MP4CreateFullAtom((MP4AtomPtr)self);
  if(err) goto bail;
  self->type                  = MP4TrackEncryptionAtomType;
  self->name                  = "track encryption";
  self->createFromInputStream = (cisfunc)createFromInputStream;
  self->destroy               = destroy;
  self->calculateSize         = calculateSize;
  self->serialize             = serialize;

  *outAtom = self;
bail:
  TEST_RETURN(err);

  return err;
}
