import sys,time
from Xlib import X,XK,display
from Xlib.ext import xtest
d=display.Display(':77'); r=d.screen().root
def wins(w):
    for c in w.query_tree().children:
        yield c; yield from wins(c)
big=max(wins(r),key=lambda w:(lambda g:g.width*g.height)(w.get_geometry()))
big.set_input_focus(X.RevertToParent,X.CurrentTime); d.sync()
for a in sys.argv[1:]:
    if a[0]=='=': time.sleep(float(a[1:])); continue
    if a.startswith("S+"):
        s=d.keysym_to_keycode(XK.string_to_keysym("Shift_L")); c=d.keysym_to_keycode(XK.string_to_keysym(a[2:])); xtest.fake_input(d,X.KeyPress,s); d.sync(); time.sleep(.1); xtest.fake_input(d,X.KeyPress,c); d.sync(); time.sleep(.15); xtest.fake_input(d,X.KeyRelease,c); xtest.fake_input(d,X.KeyRelease,s); d.sync(); time.sleep(.3); continue
    k,_,h=a.partition(':'); c=d.keysym_to_keycode(XK.string_to_keysym(k))
    xtest.fake_input(d,X.KeyPress,c); d.sync(); time.sleep(float(h or .12)); xtest.fake_input(d,X.KeyRelease,c); d.sync(); time.sleep(.25)
