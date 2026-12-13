Element ArrayRW

Vars
  Self#.tmp dd ?

PointWork doRead
  \local arr,arr.t,idx,item.t,sv.t
  DataSave data,data.type,[Self#.tmp],sv.t
  Self#.Array arr,arr.t,[Self#.tmp],data.type
  GetArrayItemType item.t,arr.t
  if arr.t > 64
    ReadInt idx,[Self#.tmp],data.type,Self#.Index,Self#.prop.Index
    comcall arr,IArray,Get,idx
    Self#.onRead eax,item.t,exit
  end if
  DataClear [Self#.tmp],sv.t
EndPoint

PointWork doWrite
  \local arr,arr.t,item.t,idx,val,sv.t
  DataSave data,data.type,[Self#.tmp],sv.t
  Self#.Array arr,arr.t,[Self#.tmp],data.type
  GetArrayItemType item.t,arr.t
  if arr.t > 64
    push eax
    ReadInt idx,[Self#.tmp],data.type,Self#.Index,Self#.prop.Index
    push idx
    \match =1,item.t \\{ ReadInt val,[Self#.tmp],data.type,Self#.Value,0 \\}
    \match =2,item.t \\{ ReadStr val,[Self#.tmp],data.type,Self#.Value,0 \\}
    \match =7,item.t \\{ ReadReal val,[Self#.tmp],data.type,Self#.Value,0 \\}
    mov_ex eax,val
    mov [esp+4],eax
    comcall arr,IArray,Set
  end if
  DataClear [Self#.tmp],sv.t
EndPoint

PointWork doAdd
  \local arr,arr.t,item.t,val,sv.t
  DataSave data,data.type,[Self#.tmp],sv.t
  Self#.Array arr,arr.t,[Self#.tmp],data.type
  GetArrayItemType item.t,arr.t
  if arr.t > 64
    \match =1,item.t \\{ ToInteger val,[Self#.tmp],data.type \\}
    \match =2,item.t \\{ ToString val,[Self#.tmp],data.type \\}
    \match =7,item.t \\{ ToReal val,[Self#.tmp],data.type \\}
    comcall arr,IArray,Add,val
  end if
  DataClear [Self#.tmp],sv.t
EndPoint

PointVar Count,data_int
  \local arr,arr.t
  Self#.Array arr,arr.t,data,data.type
  comcall arr,IArray,Count
  result equ eax
EndPoint

EndElement
