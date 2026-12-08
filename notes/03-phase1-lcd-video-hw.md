# Ace MT6261D — Phase 1: GC9305 LCD, AVI Video Player & Hardware Map

## GC9305 LCD Driver Region (`0x10023600`..`0x10024800`)
- `0x100235f8` (82 bytes)
- `0x10023654` (190 bytes)
- `0x10023714` (28 bytes)
- `0x10023734` (84 bytes)
- `0x10023794` (590 bytes)
- `0x100239fc` (40 bytes)
- `0x10023a2c` (66 bytes)
- `0x10023aa4` (76 bytes)
- `0x10023af4` (8 bytes)
- `0x10023afc` (318 bytes)
- `0x10023c40` (4 bytes)
- `0x10023c44` (2 bytes)
- `0x10023c48` (38 bytes)
- `0x10023c74` (24 bytes)
- `0x10023c90` (12 bytes)
- `0x10023c9c` (62 bytes)
- `0x10023d60` (34 bytes)
- `0x10023d8c` (36 bytes)
- `0x10023db4` (76 bytes)
- `0x10023e04` (10 bytes)
- `0x10023e34` (14 bytes)
- `0x10023e48` (304 bytes)
- `0x10023fbc` (8 bytes)
- `0x10023fcc` (108 bytes)
- `0x1002403c` (44 bytes)
- `0x10024068` (4 bytes)
- `0x1002406c` (2344 bytes)

## GC9305 LCD func (2344B) (`0x1002406c`)
- `sub_1002406C` (`0x1002406c`..`0x10024994`, `2344` bytes)
- Callers: (none)

```c
int __fastcall sub_1002406C(unsigned __int8 *a1, int a2, int a3, int a4)
{
  unsigned int v5; // r5
  int v6; // r6
  int (__fastcall *v7)(int); // r2
  int result; // r0
  unsigned int v9; // r6
  int v10; // r0
  int v11; // r0
  unsigned int v12; // r7
  int v13; // r0
  unsigned int v14; // r6
  unsigned __int8 *v15; // r0
  unsigned int v16; // r0
  bool v17; // cf
  unsigned int v18; // r0
  unsigned int i; // r0
  unsigned __int8 *v20; // r6
  unsigned int v21; // r0
  unsigned __int8 *v22; // r1
  int v23; // r7
  unsigned int v24; // r0
  int v25; // r6
  int v26; // r7
  int v27; // r0
  int v28; // r0
  unsigned int v29; // r6
  int v30; // r0
  int v31; // r7
  unsigned int v32; // r1
  unsigned __int8 *v33; // r0
  unsigned int v34; // r0
  int v35; // r1
  int v36; // r7
  char v37; // r0
  unsigned __int8 *v38; // r1
  int v39; // r0
  int v40; // r0
  int v41; // r6
  int v42; // r6
  int v43; // r0
  unsigned int v44; // r6
  int v45; // r7
  unsigned int v46; // r0
  bool v47; // zf
  bool v48; // zf
  int v49; // r0
  int v50; // r0
  unsigned int v51; // r0
  int v52; // r7
  unsigned int v53; // r7
  int v54; // r0
  unsigned int v55; // r0
  bool v56; // zf
  unsigned int v57; // r0
  int v58; // r0
  int v59; // r0
  int v60; // r0
  int v61; // r0
  unsigned int v62; // r0
  int v63; // r0
  int v64; // r7
  unsigned int v65; // r0
  __int16 v66; // r7
  int v67; // r0
  int v68; // r7
  int v69; // r0
  int v70; // r2
  unsigned int v71; // r6
  unsigned __int8 *v72; // r0
  unsigned int v73; // r0
  int v74; // r0
  unsigned int v75; // r7
  unsigned int j; // r5
  int v77; // r0
  int v78; // r0
  int v79; // r0
  int v80; // r0
  int v81; // r7
  unsigned int k; // r6
  unsigned int v83; // r5
  unsigned __int8 *v84; // r0
  int v85; // r0
  int v86; // r0
  int v87; // r0
  int v88; // r0
  int v89; // r0
  int v90; // r0
  unsigned int v91; // [sp+0h] [bp-CCh] BYREF
  int v92; // [sp+4h] [bp-C8h]
  int v93; // [sp+8h] [bp-C4h]
  unsigned int v94; // [sp+Ch] [bp-C0h]
  int v95; // [sp+10h] [bp-BCh] BYREF
  int v96; // [sp+14h] [bp-B8h]
  unsigned int v97; // [sp+1Ch] [bp-B0h]
  unsigned int v98; // [sp+20h] [bp-ACh] BYREF
  unsigned int v99; // [sp+24h] [bp-A8h]
  unsigned int v100; // [sp+28h] [bp-A4h]
  unsigned int v101; // [sp+2Ch] [bp-A0h]
  unsigned int v102; // [sp+30h] [bp-9Ch]
  unsigned int v103; // [sp+34h] [bp-98h]
  unsigned int v104; // [sp+38h] [bp-94h]
  int v105; // [sp+3Ch] [bp-90h]
  unsigned __int8 *v106; // [sp+40h] [bp-8Ch]
  unsigned __int8 *v107; // [sp+44h] [bp-88h]
  unsigned __int8 *v108; // [sp+48h] [bp-84h]
  unsigned __int8 *v109; // [sp+4Ch] [bp-80h]
  unsigned __int8 *v110; // [sp+50h] [bp-7Ch]
  unsigned __int8 *v111; // [sp+54h] [bp-78h]
  unsigned __int8 *v112; // [sp+58h] [bp-74h]
  int v113; // [sp+5Ch] [bp-70h]
  unsigned __int8 *v114; // [sp+60h] [bp-6Ch]
  unsigned __int8 *v115; // [sp+64h] [bp-68h]
  int v116; // [sp+68h] [bp-64h]
  int v117; // [sp+6Ch] [bp-60h]
  int v118; // [sp+70h] [bp-5Ch]
  unsigned __int8 *v119; // [sp+74h] [bp-58h]
  unsigned __int8 *v120; // [sp+78h] [bp-54h]
  int v121; // [sp+7Ch] [bp-50h]
  int v122; // [sp+80h] [bp-4Ch]
  unsigned __int8 *v123; // [sp+84h] [bp-48h]
  unsigned __int8 *v124; // [sp+88h] [bp-44h]
  unsigned __int8 *v125; // [sp+8Ch] [bp-40h]
  unsigned __int8 *v126; // [sp+90h] [bp-3Ch]
  unsigned __int8 *v127; // [sp+94h] [bp-38h]
  unsigned __int8 *v128; // [sp+98h] [bp-34h]
  unsigned __int8 *v129; // [sp+9Ch] [bp-30h]
  unsigned __int8 *v130; // [sp+A0h] [bp-2Ch]
  unsigned __int8 *v131; // [sp+A4h] [bp-28h]
  unsigned __int8 *v132; // [sp+A8h] [bp-24h]
  unsigned __int8 *v133; // [sp+ACh] [bp-20h]
  unsigned __int8 *v134; // [sp+B0h] [bp-1Ch]
  unsigned __int8 *v135; // [sp+B4h] [bp-18h]
  unsigned __int8 *v136; // [sp+B8h] [bp-14h]
  unsigned __int8 *v137; // [sp+BCh] [bp-10h]
  int v138; // [sp+C0h] [bp-Ch]
  int v139; // [sp+C4h] [bp-8h]
  int v140; // [sp+C8h] [bp-4h]

  v137 = a1;
  v138 = a2;
  v139 = a3;
  v140 = a4;
  v104 = 0;
  v103 = 0;
  v102 = 0;
  v101 = 0;
  v5 = 16777214;
  if ( MEMORY[0xF00D8FF0] != 0 && sub_1003886C() == 0 )
    return 512;
  if ( MEMORY[0xF00E2D54] == 0 )
    MEMORY[0xF00E2D54] = sub_1003E53C("MutexReclaim");
  v136 = a1 + 8;
  v6 = ((int (*)(void))sub_1000C070)();
  v7 = *(int (__fastcall **)(int))sub_1000C070(a1 + 4);
  v135 = a1 + 20;
  result = v7(v6);
  if ( result < 0 )
    return result;
  v134 = a1 + 288;
  a1[313] = 0;
  sub_1000C058(sub_10028E34, a1 + 28
// ... truncated ...

```

## GC9305 LCD func (590B) (`0x10023794`)
- `sub_10023794` (`0x10023794`..`0x100239e2`, `590` bytes)
- Callers: `0x1003dc68`

```c
unsigned int sub_10023794()
{
  int v0; // r0
  int v1; // r7
  int v2; // r6
  int v3; // r0
  unsigned int result; // r0
  int v5; // r0
  int v6; // r0
  int v7; // r0
  unsigned int i; // r0
  int v9; // r1
  char v10[2]; // [sp+0h] [bp-44h] BYREF
  __int16 v11; // [sp+2h] [bp-42h]
  int v12; // [sp+4h] [bp-40h] BYREF
  int v13; // [sp+8h] [bp-3Ch] BYREF
  char v14[4]; // [sp+Ch] [bp-38h] BYREF
  int v15; // [sp+14h] [bp-30h] BYREF
  int v16; // [sp+18h] [bp-2Ch]
  int v17; // [sp+1Ch] [bp-28h]
  int v18; // [sp+20h] [bp-24h]
  int v19; // [sp+24h] [bp-20h]
  _BYTE v20[4]; // [sp+28h] [bp-1Ch] BYREF
  int v21; // [sp+2Ch] [bp-18h]
  int v22; // [sp+30h] [bp-14h]
  int v23; // [sp+34h] [bp-10h]
  int v24; // [sp+38h] [bp-Ch]
  int v25; // [sp+3Ch] [bp-8h]
  int v26; // [sp+40h] [bp-4h]

  v16 = 0;
  v17 = 0;
  v18 = 0;
  v19 = 0;
  v14[0] = 1;
  sub_10041D94(MEMORY[0xF00D9EBC], 2073, v14);
  v0 = sub_10041D94(MEMORY[0xF00D9EBC], 2065, v20);
  v1 = v20[0];
  if ( v20[0] != 0 )
  {
    v10[0] = 1;
    v11 = 128;
    v0 = sub_10041D94(MEMORY[0xF00D9EBC], 2085, v10);
  }
  if ( sub_1003C318(v0) != 0 || sub_1003C008() == 1 )
  {
    v2 = sub_1003C178(2049, 0);
    v12 = 0;
    sub_1003C054(v2, 1538, &v12);
    v3 = sub_1003C158(v2);
    MEMORY[0xF00D9EB5] = 0;
    return sub_10028430(v3);
  }
  if ( v1 == 0 && sub_10028548() != 0 )
    HIBYTE(v16) = 1;
  sub_10023734(MEMORY[0xF00D9EC0], 2820, &v13);
  if ( v13 != 0 )
    LOBYTE(v16) = 1;
  v5 = sub_1003B42C(0, 0, &v15);
  sub_1005BBA0(v5);
  BYTE1(v16) = 0;
  if ( sub_100284AC() != 0 )
    BYTE1(v18) = 0;
  if ( MEMORY[0xF00DA070] != 0 )
  {
    LOBYTE(v17) = 0;
    MEMORY[0xF00D9EB4] = 0;
  }
  if ( sub_1002AEBC(0) != 0 )
  {
    BYTE1(v19) = 0;
    sub_1002AE20();
  }
  v26 = HIBYTE(v16);
  v6 = (unsigned __int8)v17;
  v25 = BYTE1(v17);
  v24 = BYTE1(v18);
  v23 = BYTE2(v18);
  v22 = HIBYTE(v18);
  v21 = (unsigned __int8)v19;
  if ( BYTE1(v18) != 0 )
    goto LABEL_45;
  if ( v23 == 0 )
  {
    if ( v22 != 0 )
      goto LABEL_45;
    if ( v21 != 0 )
      goto LABEL_22;
    if ( (_BYTE)v16 == 0 )
      goto LABEL_37;
    if ( BYTE1(v16) != 0 )
    {
      if ( (_BYTE)v17 != 0 && BYTE2(v17) != 0 )
        goto LABEL_19;
      if ( BYTE2(v16) == 0 )
        goto LABEL_32;
    }
    else if ( BYTE2(v16) == 0 )
    {
      goto LABEL_19;
    }
    if ( (_BYTE)v17 != 0 && HIBYTE(v17) != 0 )
      goto LABEL_19;
LABEL_32:
    if ( BYTE1(v16) != 0 && (_BYTE)v17 == 0 )
      goto LABEL_19;
    if ( BYTE2(v16) != 0 )
    {
      if ( (_BYTE)v17 == 0 )
        goto LABEL_19;
LABEL_38:
      if ( HIWORD(v17) == 0 && (_BYTE)v18 == 0 && v25 == 0 )
      {
        v6 = 5;
        goto LABEL_56;
      }
LABEL_42:
      if ( BYTE1(v16) == 0 || (_BYTE)v16 != 0 && (_BYTE)v18 != 0 )
      {
        if ( BYTE2(v16) != 0 )
        {
          if ( (_BYTE)v16 == 0 )
          {
            if ( (_BYTE)v17 != 0 && v25 == 0 && HIBYTE(v17) != 0 )
            {
              v6 = 7;
              goto LABEL_56;
            }
            goto LABEL_22;
          }
          if ( HIBYTE(v17) == 0 )
          {
LABEL_22:
            v6 = 6;
            goto LABEL_56;
          }
        }
        if ( v26 == 0 || (_BYTE)v18 != 0 )
        {
          while ( 1 )
          {
            v7 = sub_10041D94(MEMORY[0xF00D9EBC], 2070, 0);
            sub_100283F4(v7);
            for ( i = 0; i < 0xC350; ++i )
              ;
          }
        }
        v6 = 2;
        goto LABEL_56;
      }
LABEL_45:
      MEMORY[0xF00D9EB5] = 0;
      goto LABEL_57;
    }
LABEL_37:
    if ( (_BYTE)v17 == 0 )
      goto LABEL_42;
    goto LABEL_38;
  }
LABEL_19:
  v6 = 0;
LABEL_56:
  MEMORY[0xF00D9EB5] = v6;
LABEL_57:
  sub_100285E4(v6, BYTE2(v16), HIBYTE(v17));
  result = 0;
  do
  {
    v9 = (*((unsigned __int8 *)&v16 + result) << result) | MEMORY[0xF00D9EB8];
    result = (unsigned __int8)(result + 1);
    MEMORY[0xF00D9EB8] = v9;
  }
  while ( result < 0xE );
  return result;
}

```

## GC9305 LCD func (318B) (`0x10023afc`)
- `sub_10023AFC` (`0x10023afc`..`0x10023c3a`, `318` bytes)
- Callers: `0x1001feb4`

```c
int __fastcall sub_10023AFC(
        int a1,
        int a2,
        int a3,
        int a4,
        char a5,
        char a6,
        int a7,
        _WORD *a8,
        int a9,
        int a10,
        _DWORD *a11)
{
  int v13; // r0
  int v14; // r0
  int v15; // r0
  int v16; // r7
  int v18; // r4
  int v19; // [sp+0h] [bp-5Ch] BYREF
  int v20; // [sp+34h] [bp-28h]
  char *v21; // [sp+40h] [bp-1Ch]
  int v22; // [sp+44h] [bp-18h]
  int v23; // [sp+48h] [bp-14h]
  int v24; // [sp+4Ch] [bp-10h]
  int v25; // [sp+50h] [bp-Ch]
  int v26; // [sp+54h] [bp-8h]
  int v27; // [sp+58h] [bp-4h]

  v24 = a1;
  v25 = a2;
  v26 = a3;
  v27 = a4;
  v22 = 0;
  do
  {
    sub_100449D4(&v19);
    v13 = sub_10044A04(&v19) + 1;
    if ( v13 != 0 )
    {
      if ( v13 == 1 )
      {
        v22 = sub_10044480(v24);
        sub_10041648();
        *(_DWORD *)(v22 + 16) = 33556736;
        if ( sub_1004165C(v22, 2, v24, 0) != 0 )
        {
          v14 = *(_DWORD *)(v22 + 20);
          if ( v14 != 0 )
          {
            *(_WORD *)(v22 + 66) = v14;
            *(_WORD *)(v22 + 60) = HIWORD(v14);
          }
          else
          {
            sub_10042F74(*(_DWORD *)v22, v22 + 20);
            if ( a7 != 0 )
              sub_10034D0C(a7, v22 + 40, 32);
            *a8 = 92;
            a8[1] = 0;
            a5 = -1;
            a8[2] = 0;
            a6 = -1;
            a8[3] = 0;
          }
        }
        else
        {
          *(_DWORD *)(v22 + 20) = (*(unsigned __int16 *)(v22 + 60) << 16) + *(unsigned __int16 *)(v22 + 66);
        }
        *a11 = *(_DWORD *)(v22 + 20);
        sub_1003D4DC(v22);
        v21 = (char *)(v22 + 96);
        --*(_DWORD *)(v22 + 104);
        *v21 = a5;
        v21[1] = a6 | a5;
        v15 = sub_1003CD38(v22);
      }
      else
      {
        v15 = v20;
      }
      v23 = v15;
    }
    else if ( v22 != 0 )
    {
      if ( v23 >= 0 )
        sub_10043610(*(_DWORD *)(v22 + 4));
      else
        sub_1004448A(v22);
    }
    v16 = v20;
    if ( ((int (__fastcall *)(int *))sub_1004499C)(&v19) == 0 )
      return v16;
  }
  while ( v16 < 0 );
  if ( v23 < 0 )
    return v23;
  if ( (unsigned __int8)*v21 == 255 )
    return v23;
  if ( (unsigned __int8)v21[1] == 255 )
    return v23;
  v18 = sub_1003E900(v23, v25, v26, v27, a7, a8, a9, 0, a10);
  if ( v18 == 0 )
    return v23;
  sub_1003E8B6(v23);
  return v18;
}

```

## GC9305 LCD func (304B) (`0x10023e48`)
- `sub_10023E48` (`0x10023e48`..`0x10023f78`, `304` bytes)
- Callers: `0x1003b630`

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

## GC9305 LCD func (190B) (`0x10023654`)
- `sub_10023654` (`0x10023654`..`0x10023712`, `190` bytes)
- Callers: `0x1001feb4`, `0x10020ce4`

```c
int __fastcall sub_10023654(int a1, int a2, int a3)
{
  int v5; // r0
  int v6; // r4
  int i; // r4
  int v8; // r6
  unsigned int v9; // r7
  int v11; // r0
  unsigned int v12; // r7
  int v13; // [sp+4h] [bp-18h]
  int v14; // [sp+8h] [bp-14h]

  v13 = 0;
  v5 = sub_1003E888(a1, 46);
  if ( v5 != 0 )
  {
    v6 = (v5 + 2 - a1) / 2;
    if ( v6 != 0 && a3 << 24 != 0 )
    {
      v8 = (sub_1003E888(a2, 46) - a2) / 2 + 1 - v6;
      for ( i = v6 + 2; ; ++i )
      {
LABEL_17:
        if ( i > 520 )
          return 0;
        if ( *(_WORD *)(a1 + 2 * i) == 0 && *(_WORD *)(a2 + 2 * (i + v8)) == 0 )
          break;
        v14 = 2 * (i + v8);
        if ( *(_WORD *)(a2 + v14) == 46 )
          return 1;
        v9 = ((int (*)(void))sub_1003EF70)();
        if ( v9 > sub_1003EF70(*(unsigned __int16 *)(a2 + v14)) )
          return 1;
        v11 = *(unsigned __int16 *)(a1 + 2 * i);
        if ( v11 != 46 )
        {
          v12 = sub_1003EF70(v11);
          if ( v12 >= sub_1003EF70(*(unsigned __int16 *)(a2 + v14)) )
            continue;
        }
        return -1;
      }
      if ( v13 != 0 )
        return 0;
    }
  }
  i = 0;
  v8 = 0;
  v13 = 1;
  goto LABEL_17;
}

```

## GC9305 LCD func (108B) (`0x10023fcc`)
- `sub_10023FCC` (`0x10023fcc`..`0x10024038`, `108` bytes)
- Callers: (none)

```c
int __fastcall sub_10023FCC(int a1, int a2, unsigned int a3)
{
  void (__fastcall *v7)(int); // r0
  unsigned int i; // r4
  unsigned int v9; // r4
  unsigned int v10; // r0

  if ( sub_1000C070(a1) < a2 + a3 )
    return -27;
  sub_1003C614();
  v7 = (void (__fastcall *)(int))sub_1000C070(a1 + 278);
  v7(a1);
  for ( i = 0; i < a3; ++i )
    sub_1002B920(a1, a2 + i);
  v9 = sub_1000C070(a1 + 230);
  v10 = sub_1000C070(a1 + 306);
  if ( v9 > v10 )
    v10 = sub_10043A60(MEMORY[0xF00E2D58], 257, 0);
  sub_1003C5EC(v10);
  return 0;
}

```

## AVI movi parser (`0x103d4706`)
- `sub_103D46F8` (`0x103d46f8`..`0x103d4716`, `30` bytes)
- Callers: (none)

```c
int sub_103D46F8()
{
  int v0; // r4
  int v1; // r5
  int v2; // r1

  v2 = *(_DWORD *)(v1 + 84);
  *(_DWORD *)(v0 + 116) = v2;
  *(_BYTE *)(v0 + 21) = v2;
  return MEMORY[0xF01BA0A0];
}

```

## AVI region func (`0x103d4400`)
- `sub_103D4400` (`0x103d4400`..`0x103d4418`, `24` bytes)
- Callers: `0x102c1db6`, `0x103d43fc`

```c
int __fastcall sub_103D4400(int a1)
{
  int v1; // r4
  int v2; // r0

  if ( a1 != 0 )
    *(_DWORD *)(v1 + 112) = MEMORY[0x1053F1DA](12, a1);
  v2 = MEMORY[0x105A82F4]();
  if ( v2 == 0 )
    JUMPOUT(0x103D4420);
  return sub_103D4418(v2, v2);
}

```

## AVI region func (`0x103d4418`)
- `sub_103D4418` (`0x103d4418`..`0x103d4426`, `14` bytes)
- Callers: `0x1028465e`, `0x103d4400`

```c
// positive sp value has been detected, the output may be wrong!
void __fastcall sub_103D4418(int a1, int a2, int a3, int a4, int a5, int a6)
{
  int v6; // r4

  *(_DWORD *)(v6 + 56) = MEMORY[0x1053F1EC](12);
  __asm { POP             {R4,PC} }
}

```

## AVI region func (`0x103d4440`)
- `sub_103D4440` (`0x103d4440`..`0x103d4444`, `4` bytes)
- Callers: `0x102c1dee`

```c
void __fastcall sub_103D4440(int a1, int a2, int a3, int a4, int a5)
{
  __asm { POP             {PC} }
}

```

## AVI region func (`0x103d4448`)
- `sub_103D4448` (`0x103d4448`..`0x103d444c`, `4` bytes)
- Callers: `0x103302e0`

```c
void __fastcall sub_103D4448(int a1, int a2, int a3, int a4, int a5)
{
  __asm { POP             {PC} }
}

```

## File extension table caller (`0x1006a5e6`)
- No function found.
