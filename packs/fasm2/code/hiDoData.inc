Element DoData

PointWork doData
  \local res,res.t
  ReadData res,res.t,data,data.type,Self#.Data,Self#.prop.Data
  Self#.onEventData res,res.t,exit
EndPoint

EndElement
