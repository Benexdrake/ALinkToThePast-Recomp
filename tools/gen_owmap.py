"""Erzeugt src/alttp_owmap_gfx.h (Oberwelt-Karte 64x64) aus VRAM/CGRAM-Dumps (Mode 7, 128x128 Kacheln).
Aufruf: python tools/gen_owmap.py <vram.bin> <cgram.bin> <light|dark> [out.h]  (Dark-Dump an Light anhaengen: --append)"""
import sys
vram=open(sys.argv[1],'rb').read(); cg=open(sys.argv[2],'rb').read(); name=sys.argv[3]
tm=vram[0:0x8000:2]; ch=vram[1:0x8000:2]
pal=[]
for i in range(256):
    w=cg[2*i]|cg[2*i+1]<<8
    pal.append((((w&31)*255)//31,(((w>>5)&31)*255)//31,(((w>>10)&31)*255)//31))
# Karte: 1 Kartenpixel = 16 Weltpixel, Welt (0,0) liegt bei Kartenpixel (126,130) (kalibriert an 2 Spiel-Markern).
# Ausgabe: Ausschnitt in Originalaufloesung (1:1), indiziert + Palette; src/alttp_minimap.c zeigt davon ein 64x64-Fenster um Link.
CROP_X, CROP_Y, CROP_S = 94, 98, 320   # muss zu OWMAP_X0/Y0/S in alttp_minimap.c passen
name_cap=name.capitalize()
used=sorted({ch[tm[(y>>3)*128+(x>>3)]*64+(y&7)*8+(x&7)] for y in range(CROP_Y,CROP_Y+CROP_S) for x in range(CROP_X,CROP_X+CROP_S)})
remap={c:i for i,c in enumerate(used)}
rows=[]
for y in range(CROP_Y,CROP_Y+CROP_S):
    rows.append(','.join(str(remap[ch[tm[(y>>3)*128+(x>>3)]*64+(y&7)*8+(x&7)]]) for x in range(CROP_X,CROP_X+CROP_S)))
pl=','.join('0x%02X%02X%02X'%pal[c] for c in used)
NL=chr(10)
body='static const uint32_t kOwPal%s[%d] = { %s };'%(name_cap,len(used),pl)+NL+'static const uint8_t kOwMap%s[%d*%d] = {'%(name_cap,CROP_S,CROP_S)+NL+(','+NL).join(rows)+NL+'};'+NL
path=sys.argv[4] if len(sys.argv)>4 else 'src/alttp_owmap_gfx_%s.h'%name
open(path,'w').write('/* generiert von tools/gen_owmap.py */\n#include <stdint.h>\n'+body)
print(path)
