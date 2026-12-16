"""Exercise the actual DS frontend and all three save slots on the SDL/GL build."""
import sys
import hashlib
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
import common
from drv import Game

def shot(g,name):
    g.wait(5)
    ppm=g.shot(name)
    common.write_png(str(Path(ppm).with_suffix(".png")), *common.read_ppm(ppm))

def check_close(g):
    log=g.quit()
    assert g.p.returncode==0 and not common.sanitizer_errors(log),log[-900:]
    assert 'OEDS GPU:' in log and 'GL error' not in log and 'missing or invalid' not in log, log[-900:]

def test(w,h):
    out=f'oeds_{w}'
    args=('--screen',f'{w}x{h}')
    g=Game(out,save=None,args=args)
    data=Path(g.out,'data')
    saves=[data/f'SaveData{i}' for i in [1,2,3]]
    try:
        g.wait(4)
        shot(g,'language')
        g.tick('down')
        g.tick('select')
        assert g.boot_menu()
        g.wait(15)
        assert g.s['nitems']==5
        shot(g,'main')
        g.menu_pick(3)
        shot(g,'gallery')
        g.tick('soft1')
        g.wait(10)
        # Test unlocked entries on a disposable directory only.
        (data/'Gallery.dat').write_bytes(b'OEG\x01\xff\x7f\x00\x80')
        g.menu_pick(3)
        shot(g,'gallery_list')
        g.tick('select')
        shot(g,'picture')
        g.tick('right')
        shot(g,'next')
        g.tick('soft1')
        g.wait(10)
        g.tick('soft1')
        g.wait(12)
        g.menu_pick(0)
        assert g.s['menu']==8,g.s
        shot(g,'slots')
        g.menu_pick(1)
        shot(g,'intro')
        assert g.enter_level(2100),g.s
        shot(g,'level')
        g.wait(140)
        shot(g,'ghost')
        assert g.skip_dialogs() and g.settle(),g.s
        for k in range(3):
            g.tick('right')
            g.wait(40)
            assert g.skip_dialogs() and g.settle(),g.s
            shot(g,'level'+str(k))
            if k==0: assert saves[0].is_file(),g.s
            baseline=[p.read_bytes() for p in saves[:k]]
            g.open_menu()
            g.wait(10)
            g.menu_pick(3)
            assert g.s['menu']==111,g.s
            shot(g,'save'+str(k))
            g.menu_pick(k+1)
            if g.s['menu']==117:
                shot(g,'confirm')
                g.menu_pick(g.s['nitems']-2)
            assert g.until(lambda s:s['st']==3,600) and g.settle(),g.s
            assert saves[k].is_file() and saves[k].stat().st_size==230576, (g.s,list(data.iterdir()))
            assert baseline==[p.read_bytes() for p in saves[:k]]
        assert len({hashlib.sha256(p.read_bytes()).digest() for p in saves})==3
        pos=tuple(g.s[k] for k in ['map','x','y','ang'])
    finally:
        check_close(g)
    g=Game(out+'_load',save=str(data),args=args)
    try:
        assert g.boot_menu()
        g.wait(20)
        g.menu_pick(0)
        shot(g,'slots_full')
        g.menu_pick(3)
        assert g.s['menu']==7,g.s
        shot(g,'continue')
        g.menu_pick(1)
        assert g.enter_level(2400),g.s
        shot(g,'resumed')
        assert pos==tuple(g.s[k] for k in ['map','x','y','ang']), (pos,g.s)
    finally:
        check_close(g)
    print(f'PASS {w}x{h} GL, gallery and slots 1, 2, 3, continue after restart')

if __name__=='__main__':
    for size in (sys.argv[1:] or ['320x240','240x320']):
        test(*map(int,size.split('x')))
