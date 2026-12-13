Element Bitmap

GlobalProc
  proc Bitmap.GetWidth hbmp
    locals
      bm BITMAP
    endl
    mov eax,[hbmp]
    or eax,eax
    je .exit
    lea ecx,[bm]
    invoke GetObject,eax,sizeof.BITMAP,ecx
    mov eax,[bm.bmWidth]
  .exit:
    ret
  endp

  proc Bitmap.GetHeight hbmp
    locals
      bm BITMAP
    endl
    mov eax,[hbmp]
    or eax,eax
    je .exit
    lea ecx,[bm]
    invoke GetObject,eax,sizeof.BITMAP,ecx
    mov eax,[bm.bmHeight]
  .exit:
    ret
  endp

  proc Bitmap.Load self,hbmp
    locals
      bm  BITMAP
    endl
    push esi
    mov esi,[self]
    mov eax,[pBitmap.hBitmap]
    or eax,eax
    je @f
    invoke DeleteObject,eax
    xor eax,eax
    mov [pBitmap.hBitmap],eax
 @@:mov eax,[hbmp]
    or eax,eax
    je .exit
    lea ecx,[bm]
    invoke GetObject,eax,sizeof.BITMAP,ecx
    invoke CopyImage,[hbmp],IMAGE_BITMAP,[bm.bmWidth],[bm.bmHeight],0
    mov [pBitmap.hBitmap],eax
  .exit:
    pop esi
    ret
  endp

Vars
  Self#.hBitmap dd ?

Create
  if Self#.prop.Picture eq 0
    xor eax,eax
  else
    invoke LoadImage,[hinstance],Self#.prop.Picture,IMAGE_BITMAP,0,0,LR_DEFAULTSIZE
  end if
  mov [Self#.hBitmap],eax

Destroy
  mov eax,[Self#.hBitmap]
  or eax,eax
  je @f
  invoke DeleteObject,eax
@@:

PointWork doClear
  mov eax,[Self#.hBitmap]
  or eax,eax
  je @f
  invoke DeleteObject,eax
  xor eax,eax
  mov [Self#.hBitmap],eax
@@:
EndPoint

PointWork doLoad
  \local res
  ReadBitmap res,data,data.type,Self#.Bitmap,0
  lea ecx,[Self]
  stdcall Bitmap.Load,ecx,res
EndPoint

PointVar Bitmap,data_bitmap
  result equ [Self#.hBitmap]
EndPoint

PointVar Width,data_int
  stdcall Bitmap.GetWidth,[Self#.hBitmap]
  result equ eax
EndPoint

PointVar Height,data_int
  stdcall Bitmap.GetHeight,[Self#.hBitmap]
  result equ eax
EndPoint

EndElement
