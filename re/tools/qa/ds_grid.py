from pathlib import Path
import struct,sys,os
root=Path(__file__).resolve().parents[3]
sys.path.insert(0,str(root/'tools'))
from build_ds_audio import files
from drv import MapGrid
MAPS='m01 m02 m03 lava bug m04 m05 forge m06 m07 m08 hub menu test'.split()
class DsGrid(MapGrid):
 def __init__(self,id):
    self.name=MAPS[id-6000]
    b=files((root/'gamedata/rom.nds').read_bytes())['maps/map_'+self.name+'.bsp']
    p=25
    def read(fmt):
        nonlocal p
        r=struct.unpack_from('<'+fmt,b,p)
        p+=struct.calcsize('<'+fmt)
        return r
    p0=read('H')[0]
    p+=10*p0
    self.lines=[read('BBBBBBI') for _ in range(read('H')[0])]
    a,c=read('HH')
    self.sprites=[read('BBI') for _ in range(a)]+[read('BBBI') for _ in range(c)]
    n=read('I')[0]
    p+=8*n
    n=read('H')[0]
    tiles=read('%dH'%n)
    evs=read('%dI'%n)
    cmds=[read('BII') for _ in range(read('H')[0])]
    self.events={}
    self.commands=cmds
    for ev in evs:
        t=tiles[ev&511]&1023
        first=ev>>9&2047
        self.events[t%32,t//32]=cmds[first:first+(ev>>20&127)]
    self.solid={(i%32,i//32) for i in range(1024) if (b[p+i//2]>>(4*(i%2)))&1}
    self.doors={((x+xx)//16,(y+yy)//16) for x,y,xx,yy,t,w,flags in self.lines if 16<=t<32}
    self.solid-=self.doors
    self.blocked=set()
 def dump(self):
    spots={}
    for (x,y),commands in self.events.items():
        for op,arg,flags in commands:
            if op in [0x3b,0x3c,2,10,0x3a,0x3d]:
                print('%2d,%2d op %02x arg %08x flags %08x'%(x,y,op,arg,flags))
                spots[x,y]={59:'P',10:'L',2:'>'}.get(op,'!')
    print('   '+''.join(str(v//10) if v>=10 else ' ' for v in range(32)))
    print('   '+''.join(str(v%10) for v in range(32)))
    for y in range(32):
        print('%2d '%y+''.join(spots.get((x,y),'+' if (x,y) in self.doors else '#' if (x,y) in self.solid else '.' if (x,y) in self.events else ' ') for x in range(32)))
if __name__=='__main__':
    DsGrid(int(sys.argv[1])).dump()
