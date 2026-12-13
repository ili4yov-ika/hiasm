Element Convertor

PointWork doConvert
  \local res,nomem
  match =0,Self#.prop.Mode \\{  ; IntToStr
    ReadInt res,data,data.type,Self#.Data,0
    mov_ex eax,res
    stdcall IntToStr,eax,__rtl_temp_str,Self#.prop.Base
    Self#.onResult eax,data_str,exit
  \\}
  match =1,Self#.prop.Mode \\{  ; StrToInt
    ReadStr res,data,data.type,Self#.Data,0
    mov_ex eax,res
    stdcall StrToInt,eax,Self#.prop.Base
    Self#.onResult eax,data_int,exit
  \\}
  match =2,Self#.prop.Mode \\{  ; IntToReal
    ReadInt res,data,data.type,Self#.Data,0
    if res eqtype 0 | res eqtype eax
      mov dword [esp-4],res
      fild dword [esp-4]
    else
      fild dword res
    end if
    Self#.onResult 1,data_real_st0,exit
  \\}
  match =3,Self#.prop.Mode \\{  ; RealToInt
    ReadReal res,data,data.type,Self#.Data,0
    nomem equ 1
    match =[ any, res \\\{
      fld qword res
      restore nomem
    \\\}
    match =1, nomem \\\{
      if ~ res eq 1
        fld qword [res]
      end if
    \\\}
    sub esp,4
    fistp dword [esp]
    fwait
    pop eax
    Self#.onResult eax,data_int,exit
  \\}
EndPoint

EndElement
