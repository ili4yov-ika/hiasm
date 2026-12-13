Element Debug

PointWork doEvent
  if used __trace
    mov [__trace_on],1
  end if
  Self#.onEvent data,data.type,exit
EndPoint

PointVar Var
  if used __trace
    mov [__trace_on],1
  end if
  Self#.Data result,result.type,data,data.type
EndPoint

EndElement
