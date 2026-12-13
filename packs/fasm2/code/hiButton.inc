Element Button

BaseElements
  include 'Win.inc'
EndBase

Create
  NewControl Self,Parent,button_class,Self#.prop.Caption,BS_PUSHBUTTON

Events
  Event Self,onClick
    Self#.onClick Self#.prop.Data,Self#.prop.Data.type,Parent#.finish
    jmp Parent#.finish
  EndEvent

EndElement
