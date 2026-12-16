"""New game to the Prison and back by key input. FULL_PRISON=1 continues through Great Hall with invulnerability."""
import sys,os
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
import common
from ds_grid import DsGrid
from drv import Game,DIRS,LOCK_KEYS
run_name = os.environ.get("TESTOUT", "journey")
if not run_name or not all(c.isalnum() or c in "_-" for c in run_name):
    raise ValueError("TESTOUT must name a single test under build/qa")
g=Game(run_name,save=None,args=('--screen','320x240'),keylog=False)
g.used=0;g.wand=False
def status(l):
    s=g.s
    print(l,*(s[k] for k in ('tick','map','st','menu','x','y','ang','hp','face','msg')),flush=True)
def shot(name):
    p=g.shot(name)
    common.write_png(str(Path(p).with_suffix(".png")), *common.read_ppm(p))
def walk(x,y,face=None):
    avoid={}
    for i in range(210):
        g.skip_dialogs()
        if g.s['map']!=mid:
            status('unexpected map change');return False
        pos=g.s['x'],g.s['y']
        if pos==(x,y):
            if face is not None:g.face(face)
            g.wait(10);g.skip_dialogs()
            status('arrived')
            return True
        path=grid.path(pos,(x,y))
        if not path:
            status(('no route',(x,y),grid.blocked))
            return False
        nx,ny=step=path[0]
        angle=next(a for a,d in DIRS.items() if d==(nx-pos[0],ny-pos[1]))
        if g.s['st']==13:return False
        if g.s['hp']<=56 and g.s['st']==3 and g.log.count('Got Health Potion') + (g.log.count('Treasure Chest destroyed!') if mid==6000 else 0)>g.used:
            g.open_menu();g.wait(10);g.menu_pick(1);g.menu_pick(5)
            if g.s['menu']==503 and g.s['nitems']>3:
                g.menu_pick(3)
                assert g.s['menu']==505,g.s
                g.menu_pick(g.s['nitems']-2)
            if g.s['menu']==503:g.menu_pick(1)
            g.used+=1
            g.skip_dialogs()
            status('potion')
            continue
        if g.step(angle):
            avoid.pop(step,None)
            continue
        g.skip_dialogs()
        if (g.s['x'],g.s['y'])!=pos:continue
        avoid[step]=avoid.get(step,0)+1
        status(('obstacle',step,avoid[step]))
        if g.s['face']=='Slime' and not g.wand:
            g.tick('star');g.wait(32);g.skip_dialogs();g.wand=True
        elif g.s['face']!='Slime' and g.wand:
            g.tick('7');g.wait(32);g.skip_dialogs();g.wand=False
        if avoid[step]>=(2 if g.s['face']=='Healing Crystal' else 52 if mid==6002 else 24):
            grid.blocked.add(step);continue
        g.tick('select');g.wait(32)
        g.skip_dialogs()
        if g.s['st']==8:
            status('unexpected lock');return False
    status('timeout');return False
def rune(target):
    g.tick('select');g.wait(24)
    g.skip_dialogs()
    status('rune')
    assert g.s['st']==8,g.s
    for ch in target:
        g.tick(LOCK_KEYS[ch]);g.wait(12)
    g.wait(30);g.skip_dialogs();status('solved')
    print(g.log[-4:])
def transition(dst):
    last=None
    for i in range(2500):
        s=g.s
        key=''
        if s['st'] in (7,12,9):key='select' if i%20==0 else ''
        elif s['st']==3 and s['map']!=dst:key='up' if i%45==0 else ''
        elif s['st']==2 and s['map']!=dst:key='select' if i%40==0 else ''
        if (s['map'],s['st'],s['menu'])!=last:
            last=(s['map'],s['st'],s['menu']);status('transition')
        if s['map']==dst and (s['st']==3 or s['st']==2 and s['menu']>=302):
            g.wait(30)
            return True
        g.tick(key)
    return False
try:
    g.wait(4);g.tick('select');assert g.boot_menu()
    g.wait(15);g.menu_pick(0);g.menu_pick(1)
    assert g.enter_level(2100)
    g.wait(140);g.skip_dialogs();g.settle()
    status('start')
    mid=6000;grid=DsGrid(mid)
    if os.getenv('INVINCIBLE',os.getenv('FULL_PRISON','0'))=='1':g.cmd('god')
    shot('start')
    if os.getenv('INVINCIBLE',os.getenv('FULL_PRISON','0'))!='1':assert walk(10,7)
    assert walk(19,13,0)
    shot('blue')
    rune('1234')
    if os.getenv('INVINCIBLE',os.getenv('FULL_PRISON','0'))!='1':assert walk(26,16)
    assert walk(12,18,512)
    shot('red')
    rune('2311')
    assert walk(4,16,768)
    shot('portal')
    assert transition(6011),g.s
    status('lair');shot('lair')
    g.skip_dialogs();g.settle()
    mid=6011;grid=DsGrid(mid)
    assert walk(7,10,512)
    shot('prison_door')
    assert transition(6001),g.s
    g.skip_dialogs();g.settle();status('prison');shot('prison')
    mid=6001;grid=DsGrid(mid)
    assert walk(27,2,256)
    shot('return_door')
    assert transition(6011),g.s
    g.skip_dialogs();g.settle();status('return');shot('return')
    mid=6011;grid=DsGrid(mid)
    assert walk(7,10,512)
    assert transition(6001),g.s
    g.skip_dialogs();g.settle();status('back')
    mid=6001;grid=DsGrid(mid)
    print('PASS 6000 -> 6011 -> 6001 -> 6011 -> 6001')
    if os.getenv('FULL_PRISON')=='1':
        def use(x,y,a):
            assert walk(x,y,a),g.s
            g.tick('select');g.wait(65);g.skip_dialogs()
            status('use')
            print(g.log[-3:])
        grid.blocked.update([(27,1),(29,6),(24,24),(24,13),(9,10),(8,12)])
        use(19,6,768)
        use(17,19,512)
        use(11,23,768)
        grid.blocked.discard((9,10))
        grid.blocked.discard((8,12))
        assert walk(10,11,256)
        use(1,8,512)
        assert walk(10,11,256)
        rune('4231')
        assert walk(23,14,0)
        rune('3132')
        grid.blocked.clear()
        assert walk(28,15,768)
        assert walk(28,17,768)
        assert walk(28,19,768)
        assert walk(28,29,768)
        assert walk(28,30,256)
        shot('sonya')
        grid.solid.discard((24,28)) # opened by the boss script
        assert walk(24,25,256)
        shot('great_door')
        assert transition(6002),g.s
        g.skip_dialogs();g.settle();status('great_hall');shot('great_hall')
        print('PASS 6001 -> 6002')
        # Restart the executable, then continue the first slot's autosave.
        data=Path(g.out,'data').resolve()
        target=Path(g.out).name+'_continue'
        log=g.quit()
        assert g.p.returncode==0 and not common.sanitizer_errors(log),log[-900:]
        g=Game(target,save=str(data),args=('--screen','320x240'),keylog=False)
        g.used=0;g.wand=False
        assert g.boot_menu()
        g.wait(20);g.menu_pick(0);g.menu_pick(1);g.menu_pick(1)
        assert g.enter_level(2400),g.s
        g.skip_dialogs();g.settle()
        status('reloaded')
        assert g.s['map']==6002
        if os.getenv('INVINCIBLE','1')=='1':g.cmd('god')
        mid=6002;grid=DsGrid(mid)
        grid.blocked.update([(20,27),(22,6),(24,10),(22,21),(27,21)])
        assert walk(18,22,256)
        rune('3323')
        use(14,11,256)
        assert walk(11,12)
        print(g.log[-5:])
        assert walk(14,11,256)
        g.open_menu();g.wait(10);g.menu_pick(1);g.menu_pick(7)
        status('other')
        shot('other')
        # The DS starting inventory includes Elven Ale. Use the stronger Dwarven Ale.
        assert g.s['menu']==504 and g.s['nitems']>4,g.s
        g.menu_pick(4)
        assert g.s['menu']==505,g.s
        shot('drink')
        g.menu_pick(g.s['nitems']-2)
        if g.s['menu']==504:g.menu_pick(1)
        g.skip_dialogs()
        status('drank')
        use(14,11,256)
        assert walk(15,5,0)
        rune('2222')
        use(18,4,0)
        grid.blocked.discard((22,21))
        assert walk(22,22,256)
        assert walk(23,10,0)
        shot('hallportal')
        assert transition(6011),g.s
        g.skip_dialogs();g.settle();status('hall_return')
        mid=6011;grid=DsGrid(mid)
        assert walk(7,9,256)
        shot('hall_door')
        assert transition(6002),g.s
        g.skip_dialogs();g.settle();status('hall_again')
        print('PASS 6002 -> 6011 -> 6002')
        mid=6002;grid=DsGrid(mid)
        grid.blocked.update([(20,27),(22,6),(24,10)])
        use(22,10,512)
        use(22,7,256)
        assert transition(6005),g.s
        g.skip_dialogs();g.settle();status('labyrinth');shot('labyrinth')
        print('PASS 6002 -> 6005')
finally:
    print('last',g.log[-8:])
    shot('last')
    log=g.quit()
    assert g.p.returncode==0 and not common.sanitizer_errors(log),log[-900:]
