Element Length

Vars
  Self#.Len dd ?

PointWork doLength
  \local res
  ReadStr res,data,data.type,Self#.Str,0
  mov_ex eax,res
  call __strlen
  dec eax
  mov [Self#.Len],eax
  Self#.onLength [Self#.Len],data_int,exit
EndPoint

PointVar Result,data_int
  result equ [Self#.Len]
EndPoint

EndElement
