# Ace MT6261D — Media, Video, G2D, GDI & Audio Pipeline (IDA Pro 9.5)

## mjpeg_dec_init (MJPEG_DEC_EVEVT) (`0x1041f22c`)
- **Function:** `sub_1041F22C` (`0x1041f22c`..`0x1041f256`, `42` bytes)
- **Callers:** (none found yet)

```c
int sub_1041F22C()
{
  ((void (__fastcall *)(int, int, _DWORD))((char *)&loc_1024C8CA + 2))(12, 344981510, 0);
  if ( MEMORY[0xF01BA848] == 0 )
  {
    MEMORY[0xF01BA88C] = ((int (__fastcall *)(int (*)()))loc_1024ADCE)(sub_1041F260);
    MEMORY[0xF01BA848] = 1;
  }
  return 0;
}

```

## g2d_common_api.c landmark (`0x100125e4`)
- **Function:** `g2d_common_api_fn` (`0x100125d0`..`0x100125ee`, `30` bytes)
- **Callers:** `0x100125b0`

```c
void __fastcall g2d_common_api_fn(int a1, int a2, int a3, int a4, int a5, int a6)
{
  sub_1004B66C();
  MEMORY[0xF016D818] = 269298832;
  MEMORY[0xF016D824] = 1;
  MEMORY[0xF016D81C] = 0;
  sub_1003AA78();
  __asm { POP             {R4,PC} }
}

```

## gdi_image_hwjpg_v2.c landmark (`0x1004bdce`)
- **Function:** `gdi_hwjpg_fn` (`0x1004bdb0`..`0x1004c2ce`, `1310` bytes)
- **Callers:** `0x1004bd98`

```c
// positive sp value has been detected, the output may be wrong!
int __fastcall gdi_hwjpg_fn(
        int a1,
        int a2,
        int a3,
        int a4,
        int a5,
        int a6,
        int a7,
        int a8,
        int a9,
        int a10,
        int a11,
        int a12,
        int a13,
        int a14,
        int *a15,
        int a16,
        int a17,
        int a18,
        int a19,
        int a20,
        int a21)
{
  int v21; // r0
  int (*v22)(); // r1
  unsigned int v23; // r0
  int v24; // r1
  int v25; // r1
  int v26; // r2
  int v28; // r4
  int v29; // r5
  int v30; // r7
  int v32; // r1
  int v33; // r6
  int v34; // r0
  int v35; // r1
  bool v36; // zf
  int v37; // r0
  int v38; // r5
  int v39; // r0
  int v40; // r0
  int v41; // r2
  int v42; // r0
  unsigned int v43; // r3
  int v44; // r1
  int v45; // r12
  signed int v46; // r2
  int v47; // r3
  signed int v48; // r2
  int v49; // r3
  int v50; // r3
  int v51; // r2
  signed int v52; // r0
  int v53; // r1
  int v54; // r2
  int v55; // r3
  int v56; // r7
  int v57; // r3
  unsigned int v58; // [sp-94h] [bp-94h] BYREF
  unsigned int v59; // [sp-90h] [bp-90h] BYREF
  unsigned int v60; // [sp-8Ch] [bp-8Ch] BYREF
  unsigned int v61; // [sp-88h] [bp-88h] BYREF
  int v62; // [sp-84h] [bp-84h]
  int v63; // [sp-80h] [bp-80h]
  int v64; // [sp-7Ch] [bp-7Ch]
  int v65; // [sp-78h] [bp-78h]
  int v66; // [sp-74h] [bp-74h] BYREF
  int v67; // [sp-70h] [bp-70h] BYREF
  int v68; // [sp-6Ch] [bp-6Ch] BYREF
  int v69; // [sp-68h] [bp-68h] BYREF
  int v70; // [sp-64h] [bp-64h] BYREF
  _BYTE v71[64]; // [sp-60h] [bp-60h] BYREF
  int v72; // [sp-20h] [bp-20h]
  int v73; // [sp-1Ch] [bp-1Ch]
  int v74; // [sp-18h] [bp-18h]
  int v75; // [sp-14h] [bp-14h]
  int v76; // [sp-10h] [bp-10h]
  int v77; // [sp-Ch] [bp-Ch]
  int v78; // [sp-8h] [bp-8h]
  int v79; // [sp-4h] [bp-4h]

  sub_103F0874(*(_DWORD *)(a4 + 4), (int)&v61, (int)&v60, (int)&v59, (int)&v58);
  if ( (v29 & 0x2000) != 0 )
    v59 = v58;
  while ( 1 )
  {
    v69 = ((int (__fastcall *)(unsigned int, const char *, int))sub_1003885C)(
            v61,
            "plutommi\\Framework\\GDI\\gdisrc\\gdi_image_hwjpg_v2.c",
            1063);
    if ( v69 != 0 )
      goto LABEL_10;
    if ( v61 == v60 )
      break;
    v61 >>= 1;
    if ( v61 < v60 )
      v61 = v60;
  }
  if ( v61 != 0 )
  {
    v69 = ((int (__fastcall *)(unsigned int, int))sub_1003BE74)(v60, 1);
    if ( v69 == 0 )
      goto LABEL_136;
    v66 = 1;
  }
LABEL_10:
  while ( 1 )
  {
    v32 = *(_BYTE *)(a4 + 1) != 0 ? 2 : 1;
    v70 = ((int (__fastcall *)(unsigned int, int))sub_1003BE74)(v59, v32);
    if ( v70 != 0 )
      break;
    if ( v59 == v58 )
    {
      if ( v59 != 0 )
        goto LABEL_136;
      break;
    }
    v59 >>= 1;
    if ( v59 < v58 )
      v59 = v58;
  }
  MEMORY[0xF0126D08] = sub_103F0A48(MEMORY[0xF0126D04], v69, v61, v70, v59);
  if ( MEMORY[0xF0126D08] != 0 )
    JUMPOUT(0x1004BDAC);
  v33 = ((int (__fastcall *)(_DWORD, unsigned int *))sub_10053C6C)(*(unsigned __int8 *)(v28 + 9), &v61);
  if ( v33 != 0 )
  {
    v33 = -1404;
    goto LABEL_110;
  }
  if ( *(_BYTE *)(v28 + 9) == 6 )
    v34 = sub_103F0ACC(
            MEMORY[0xF0126D04],
            *(_DWORD *)(v28 + 32),
            0,
            0,
            *(unsigned __int16 *)(v28 + 4),
            *(unsigned __int16 *)(v28 + 6),
            (unsigned __int8)v61);
  else
    v34 = sub_103839FC(
            MEMORY[0xF0126D04],
            *(_DWORD *)(v28 + 32),
            *(unsigned __int16 *)(v28 + 4),
            *(unsigned __int16 *)(v28 + 6),
            (unsigned __int8)v61);
  MEMORY[0xF0126D08] = v34;
  if ( v34 != 0 )
  {
    v33 = -1;
    goto LABEL_110;
  }
  if ( a21 == 0 )
    ((void (__fastcall *)(_DWORD, int))sub_10383A56)(MEMORY[0xF0126D04], 1);
  ((void (__fastcall *)(_DWORD, unsigned int *, unsigned int *))sub_103F0834)(MEMORY[0xF0126D04], &v61, &v60);
  if ( a14 == 0 )
  {
    v30 = (unsigned __int16)v61;
    v63 = (unsigne
// ... truncated ...

```

## gdi_layer.c landmark (`0x100555ba`)
- **Function:** `sub_100555BA` (`0x100555ba`..`0x1005560c`, `82` bytes)
- **Callers:** `0x100555b8`

```c
void __fastcall sub_100555BA(int a1, int a2, int a3, int a4, int a5, int a6, int a7, int a8, int a9)
{
  int v9; // r5
  int v10; // r6
  int i; // r4

  if ( sub_10037C98(*(_DWORD *)(v10 + 28), v9, 0, 32) == 0 )
  {
    for ( i = 0; i < 12; ++i )
    {
      if ( (*(_BYTE *)(324 * i - 267502791) & 0x15) == 0x11 )
        sub_1003A480();
    }
    sub_10037C98(*(_DWORD *)(v10 + 28), v9, 0, 32);
  }
  __asm { POP             {R4-R7,PC} }
}

```

## GC9305 LCD init (`0x10023f5e`)
- **Function:** `sub_10023E48` (`0x10023e48`..`0x10023f78`, `304` bytes)
- **Callers:** `0x1003b630`

```c
BOOL sub_10023E48()
{
  MEMORY[0xA001011C] &= 0xFFFFFF8F;
  MEMORY[0xA001011C] |= 0x50u;
  MEMORY[0xA0450028] &= ~0x1000000u;
  MEMORY[0xA045002C] = 2 * (MEMORY[0xA045002C] >> 1);
  MEMORY[0xA0450028] = 8 * (MEMORY[0xA0450028] >> 3);
  MEMORY[0xA0450F80] = 218;
  MEMORY[0xF0107FDC] = 20;
  do
    --MEMORY[0xF0107FDC];
  while ( MEMORY[0xF0107FDC] != 0 );
  MEMORY[0xF01A0CD6] = MEMORY[0xA0450F90];
  MEMORY[0xA045002C] |= 1u;
  MEMORY[0xA045002C] &= ~1u;
  MEMORY[0xA0450028] = 8 * (MEMORY[0xA0450028] >> 3);
  MEMORY[0xA0450F80] = 219;
  MEMORY[0xF0107FDC] = 20;
  do
    --MEMORY[0xF0107FDC];
  while ( MEMORY[0xF0107FDC] != 0 );
  MEMORY[0xF01A0CD7] = MEMORY[0xA0450F90];
  MEMORY[0xA045002C] |= 1u;
  MEMORY[0xA045002C] = 2 * (MEMORY[0xA045002C] >> 1);
  MEMORY[0xA0450028] = 8 * (MEMORY[0xA0450028] >> 3);
  MEMORY[0xA0450F80] = 220;
  MEMORY[0xF0107FDC] = 20;
  do
    --MEMORY[0xF0107FDC];
  while ( MEMORY[0xF0107FDC] != 0 );
  MEMORY[0xF01A0CD8] = MEMORY[0xA0450F90];
  MEMORY[0xA045002C] |= 1u;
  MEMORY[0xA045002C] = 2 * (MEMORY[0xA045002C] >> 1);
  MEMORY[0xA0450028] = 8 * (MEMORY[0xA0450028] >> 3);
  MEMORY[0xA0450F80] = 220;
  MEMORY[0xF0107FDC] = 20;
  do
    --MEMORY[0xF0107FDC];
  while ( MEMORY[0xF0107FDC] != 0 );
  MEMORY[0xF01A0CD9] = MEMORY[0xA0450F90];
  MEMORY[0xA045002C] |= 1u;
  MEMORY[0xA0450028] |= 0x1000000u;
  MEMORY[0xA001011C] &= 0xFFFFFF8F;
  sub_1003B3D4(
    192,
    "GC9305 LCD_id check:%x,%x,%x,%x,",
    MEMORY[0xF01A0CD6],
    MEMORY[0xF01A0CD7],
    MEMORY[0xF01A0CD8],
    MEMORY[0xA0450F90]);
  return MEMORY[0xF01A0CD7] == 147 && MEMORY[0xF01A0CD8] == 5;
}

```

## aud_player_media.c landmark (`0x10264cc4`)
- Could not create function at this address.

## mdi_common.c landmark (`0x103bff6a`)
- **Function:** `sub_103BFF4A` (`0x103bff4a`..`0x103bff96`, `76` bytes)
- **Callers:** `0x102842a0`, `0x103bff48`, `0x103bff96`

```c
void __fastcall sub_103BFF4A(
        int a1,
        int a2,
        int a3,
        int a4,
        int a5,
        int a6,
        int a7,
        int a8,
        int a9,
        int a10,
        int a11,
        int a12)
{
  unsigned __int8 *v12; // r4
  int v13; // r5
  int v14; // r0

  a5 = a1;
  MEMORY[0x101EDB32]();
  MEMORY[0x101E83D4](v12);
  if ( *(_BYTE *)(12 * *v12 - 266776060) != 0 )
  {
    v14 = MEMORY[0x101EE3D2]();
    MEMORY[0x104E31C8](v14, &a5, "plutommi\\service\\mdi\\mdisrc\\mdi_common.c", 1842);
    *(_BYTE *)(12 * *v12 - 266776060) = v13;
  }
  *(_BYTE *)(12 * *v12 - 266776052) = v13;
  *(_DWORD *)(12 * *v12 - 266776056) = v13;
  *(_WORD *)(12 * *v12 - 266776058) = v13;
  __asm { POP             {R1-R7,PC} }
}

```

## daf_seek.c landmark (`0x102c2c50`)
- **Function:** `sub_102C2C28` (`0x102c2c28`..`0x102c2cee`, `198` bytes)
- **Callers:** (none found yet)

```c
int __fastcall sub_102C2C28(int a1, _WORD *a2, _WORD *a3, int a4)
{
  int v5; // r4
  int v6; // r6
  int v8; // r0
  __int16 v9; // r2
  __int16 v10; // r2
  int v11; // [sp+0h] [bp-1Ch] BYREF
  int v12; // [sp+4h] [bp-18h]
  _DWORD v13[2]; // [sp+8h] [bp-14h] BYREF
  _WORD *v14; // [sp+10h] [bp-Ch]
  _WORD *v15; // [sp+14h] [bp-8h]
  int v16; // [sp+18h] [bp-4h]

  v13[1] = a1;
  v14 = a2;
  v15 = a3;
  v16 = a4;
  v5 = 0;
  v6 = 0;
  if ( *(int *)(a1 + 56) < 4608 || *(_BYTE *)(a1 + 1375) != 0 )
  {
    v11 = ((int (*)(void))" wrong")();
    if ( v11 == 0 )
      return 0;
    v6 = 1;
  }
  else
  {
    v11 = *(_DWORD *)(a1 + 52);
  }
  v12 = *(_DWORD *)(a1 + 1392);
  while ( 1 )
  {
    ++v5;
    if ( sub_1037E9DE(a1, v11, v13) != 0 )
      break;
    if ( v5 >= 4 )
    {
      if ( v6 != 0 )
        sub_100EBF92(&v11, "hal\\audio\\src\\v1\\comp\\daf_seek.c", 618);
      *(_DWORD *)(a1 + 1392) = v12;
      return 0;
    }
  }
  v8 = v11 + v13[0];
  v9 = *(unsigned __int8 *)(v11 + v13[0]) | (*(unsigned __int8 *)(v11 + v13[0] + 1) << 8);
  *v14 = v9;
  *(_WORD *)(a1 + 1440) = v9;
  v10 = *(unsigned __int8 *)(v8 + 2) | (*(unsigned __int8 *)(v8 + 3) << 8);
  *v15 = v10;
  *(_WORD *)(a1 + 1442) = v10;
  if ( v16 != 0 )
    *(_WORD *)(2 * ((unsigned __int8)v15 >> 4) + a1 + 1608) = *(_WORD *)(2 * ((unsigned __int8)v15 >> 4) + a1 + 1578);
  if ( v6 != 0 )
    sub_100EBFF0(&v11, "hal\\audio\\src\\v1\\comp\\daf_seek.c", 611);
  return 1;
}

```

## File Extension & MIME Table Xrefs
- **file_ext_tbl (.avi/.3gp/.mp4)** (`0x1006a5e8`): `0x1006a5e6`
- **mime_type_tbl (video/avi, video/mp4)** (`0x100c6bc0`): (none)
- **movi fourCC** (`0x103d4708`): `0x103d4706`
