/**
 * @file CencSampleEncryptionGroupEntry.c
 * @brief Serializes and parses the CencSampleEncryptionInformationGroupEntry ('seig') payload of a
 * SampleGroupDescriptionBox, ISO/IEC 23001-7 (CENC) 6.
 */

#include "MP4Atoms.h"
#include <stdlib.h>
#include <string.h>

#define SEIG_KID_SIZE 16
#define SEIG_MAX_CONSTANT_IV_SIZE 16

static int ivIsConstant(const ISOCencKeyEntry *key) { return key->Per_Sample_IV_Size == 0; }

static MP4Err checkEntry(const ISOCencGroupEntry *entry)
{
  MP4Err err = MP4NoErr;
  u32 i;

  if(entry == NULL) BAILWITHERROR(MP4BadParamErr);
  if(entry->multi_key_flag > 1) BAILWITHERROR(MP4BadParamErr);
  if(entry->multi_key_flag == 0 && entry->key_count != 1) BAILWITHERROR(MP4BadParamErr);
  if(entry->key_count > 0xFFFF) BAILWITHERROR(MP4BadParamErr);
  if(entry->key_count > 0 && entry->keys == NULL) BAILWITHERROR(MP4BadParamErr);
  if(entry->crypt_byte_block > 15 || entry->skip_byte_block > 15) BAILWITHERROR(MP4BadParamErr);
  if(entry->isProtected > 1) BAILWITHERROR(MP4BadParamErr);
  for(i = 0; i < entry->key_count; i++)
  {
    const ISOCencKeyEntry *key = &entry->keys[i];
    if(key->Per_Sample_IV_Size != 0 && key->Per_Sample_IV_Size != 8 &&
       key->Per_Sample_IV_Size != 16)
      BAILWITHERROR(MP4BadParamErr);
    if(key->constant_IV_size > SEIG_MAX_CONSTANT_IV_SIZE) BAILWITHERROR(MP4BadParamErr);
    if(!ivIsConstant(key) && key->constant_IV_size != 0) BAILWITHERROR(MP4BadParamErr);
    if(entry->isProtected && ivIsConstant(key) && key->constant_IV_size != 8 &&
       key->constant_IV_size != 16)
      BAILWITHERROR(MP4BadParamErr);
  }
bail:
  return err;
}

MP4Err ISOSerializeCencGroupEntry(const ISOCencGroupEntry *entry, MP4Handle outH)
{
  MP4Err err;
  u32 i, size;
  u8 *p;

  err = checkEntry(entry);
  if(err) goto bail;
  if(outH == NULL) BAILWITHERROR(MP4BadParamErr);

  size = 3 + (entry->multi_key_flag ? 2 : 0);
  for(i = 0; i < entry->key_count; i++)
  {
    size += 1 + SEIG_KID_SIZE;
    if(ivIsConstant(&entry->keys[i])) size += 1 + entry->keys[i].constant_IV_size;
  }
  err = MP4SetHandleSize(outH, size);
  if(err) goto bail;

  p    = (u8 *)*outH;
  *p++ = (u8)(entry->multi_key_flag << 7);
  *p++ = (u8)((entry->crypt_byte_block << 4) | entry->skip_byte_block);
  *p++ = (u8)entry->isProtected;
  if(entry->multi_key_flag)
  {
    *p++ = (u8)(entry->key_count >> 8);
    *p++ = (u8)(entry->key_count & 0xFF);
  }
  for(i = 0; i < entry->key_count; i++)
  {
    const ISOCencKeyEntry *key = &entry->keys[i];
    *p++                       = (u8)key->Per_Sample_IV_Size;
    memcpy(p, key->KID, SEIG_KID_SIZE);
    p += SEIG_KID_SIZE;
    if(ivIsConstant(key))
    {
      *p++ = (u8)key->constant_IV_size;
      memcpy(p, key->constant_IV, key->constant_IV_size);
      p += key->constant_IV_size;
    }
  }
bail:
  return err;
}

MP4Err ISOParseCencGroupEntry(MP4Handle inH, ISOCencGroupEntry *out)
{
  MP4Err err;
  u32 i, size, remaining;
  const u8 *p;
  const u8 *end;

  if(inH == NULL || out == NULL) return MP4BadParamErr;
  memset(out, 0, sizeof(*out));
  err = MP4GetHandleSize(inH, &size);
  if(err) goto bail;
  p   = (const u8 *)*inH;
  end = p + size;

  if(size < 3) BAILWITHERROR(MP4BadDataErr);
  out->multi_key_flag   = p[0] >> 7;
  out->crypt_byte_block = p[1] >> 4;
  out->skip_byte_block  = p[1] & 0xF;
  out->isProtected      = p[2];
  p += 3;
  if(out->isProtected > 1) BAILWITHERROR(MP4BadDataErr);

  if(out->multi_key_flag)
  {
    if(end - p < 2) BAILWITHERROR(MP4BadDataErr);
    out->key_count = ((u32)p[0] << 8) | p[1];
    p += 2;
  }
  else
    out->key_count = 1;

  /* A key entry takes at least 1 + 16 bytes; bound the count before allocating. */
  remaining = (u32)(end - p);
  if(out->key_count > remaining / (1 + SEIG_KID_SIZE)) BAILWITHERROR(MP4BadDataErr);
  if(out->key_count > 0)
  {
    out->keys = (ISOCencKeyEntry *)calloc(out->key_count, sizeof(ISOCencKeyEntry));
    if(out->keys == NULL) BAILWITHERROR(MP4NoMemoryErr);
  }
  for(i = 0; i < out->key_count; i++)
  {
    ISOCencKeyEntry *key = &out->keys[i];
    if(end - p < 1 + SEIG_KID_SIZE) BAILWITHERROR(MP4BadDataErr);
    key->Per_Sample_IV_Size = p[0];
    if(key->Per_Sample_IV_Size != 0 && key->Per_Sample_IV_Size != 8 &&
       key->Per_Sample_IV_Size != 16)
      BAILWITHERROR(MP4BadDataErr);
    memcpy(key->KID, p + 1, SEIG_KID_SIZE);
    p += 1 + SEIG_KID_SIZE;
    if(ivIsConstant(key))
    {
      if(end - p < 1) BAILWITHERROR(MP4BadDataErr);
      key->constant_IV_size = *p++;
      if(key->constant_IV_size > SEIG_MAX_CONSTANT_IV_SIZE || end - p < (long)key->constant_IV_size)
        BAILWITHERROR(MP4BadDataErr);
      if(out->isProtected && key->constant_IV_size != 8 && key->constant_IV_size != 16)
        BAILWITHERROR(MP4BadDataErr);
      memcpy(key->constant_IV, p, key->constant_IV_size);
      p += key->constant_IV_size;
    }
  }
  /* Bytes after the defined fields are reserved for future extensions and are ignored. */
  return MP4NoErr;
bail:
  ISOFreeCencGroupEntry(out);
  return err;
}

void ISOFreeCencGroupEntry(ISOCencGroupEntry *entry)
{
  if(entry == NULL) return;
  free(entry->keys);
  memset(entry, 0, sizeof(*entry));
}
