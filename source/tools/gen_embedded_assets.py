import os
from PIL import Image
root=r"C:\Users\HP\Documents\Default Project\DeadOps"
def arr(name,data):
    lines=[]
    for i in range(0,len(data),16):
        lines.append("        "+",".join("0x%02X"%b for b in data[i:i+16])+",")
    return "    inline constexpr unsigned char %s[] = {\n%s\n    };\n"%(name,"\n".join(lines))
out=["#pragma once\n","// Embedded GUI assets. Generated from assets/, fonts/ and sfx/.\n","namespace embedded {\n"]
tex={}
for name in ("arrow","toggle","updown"):
    im=Image.open(os.path.join(root,"assets",name+".png")).convert("RGBA")
    tex[name]=im.tobytes()
    out.append(arr(name+"_pixels",tex[name]))
    out.append("    inline constexpr int %s_w = %d, %s_h = %d;\n"%(name,im.width,name,im.height))
font=open(os.path.join(root,"fonts","Metrophobic.ttf"),"rb").read()
out.append(arr("metrophobic_ttf",font))
wavs={}
for name in ("back","close","nav","open","select","updown"):
    wavs[name]=open(os.path.join(root,"sfx",name+".wav"),"rb").read()
    out.append(arr("sfx_"+name,wavs[name]))
out.append("} // namespace embedded\n")
p=os.path.join(root,"source","core","embedded_assets.hpp")
open(p,"w",encoding="utf-8").write("".join(out))
print("header bytes",os.path.getsize(p))