Element Case

PointWork doCase
    \local ..false,..true,cond
    cond = 0
    if data eqtype 0
        ;две константы
        Icond cond,data,Self#.prop.Value
    else
        match =1,Self#.prop.Value.type \\{
          cmp data,Self#.prop.Value
        \\}
        match =2,Self#.prop.Value.type \\{
          push eax
          mov_ex eax,data
          mov edx,Self#.prop.Value
          call __strcmp
          or al,al
          pop eax
        \\}
    end if
    if ..true > ..false
        if ..end > ..true
            Jcond cond,..true
        else
            Jcond cond,exit
        end if
    else
        Jcond 5-cond,exit
    end if
  ..false:
    if cond <= 5
        Self#.onNextCase data,data.type,exit
        if $ > ..false & ..end > ..true
            jmp exit
        end if
    end if
  ..true:
    if cond >= 0
        Self#.onTrue data,data.type,exit
    end if
EndPoint

EndElement
