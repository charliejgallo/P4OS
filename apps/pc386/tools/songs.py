"""Two public domain pieces typed in note by note (no one else's file): the C major prelude of Bach's
Well-Tempered Clavier I (BWV 846), even sixteenths, and the opening of Beethoven's Fuer Elise (WoO 59)."""
import struct,sys
N={'C':0,'D':2,'E':4,'F':5,'G':7,'A':9,'B':11}
def p(s): return 12*(int(s[-1])+1)+N[s[0]]+(1 if '#' in s else 0)
def vl(n):
    b=[n&127]; n>>=7
    while n: b.insert(0,(n&127)|128); n>>=7
    return bytes(b)
def write(path,ev,us):            # ev: (start, length, note, velocity), in sixteenths
    T=[]
    for s,l,n,v in ev:
        T.append((round(s*24),1,bytes((0x90,n,v)))); T.append((round((s+l)*24)-1,0,bytes((0x80,n,0))))
    T.sort(); d=b'\x00\xff\x51\x03'+us.to_bytes(3,'big')+b'\x00\xc0\x00'; t=0
    for a,_,m in T: d+=vl(a-t)+m; t=a
    d+=vl(48)+b'\xff\x2f\x00'
    open(path,'wb').write(b'MThd'+struct.pack('>IHHH',6,0,1,96)+b'MTrk'+struct.pack('>I',len(d))+d); return t/96*us/1e6
bars='''C4 E4 G4 C5 E5|C4 D4 A4 D5 F5|B3 D4 G4 D5 F5|C4 E4 G4 C5 E5|C4 E4 A4 E5 A5|C4 D4 F#4 A4 D5|B3 D4 G4 D5 G5
B3 C4 E4 G4 C5|A3 C4 E4 G4 C5|D3 A3 D4 F#4 C5|G3 B3 D4 G4 B4'''.replace('\n','|').split('|')
ev=[]; t=0
for b in bars:
    a=[p(x) for x in b.split()]
    for _ in 0,1:
        for i in (0,1,2,3,4,2,3,4): ev.append((t,1,a[i],90 if i else 105)); t+=1
for x in 'C3 G3 C4 E4 C5'.split(): ev.append((t,12,p(x),95))
print('bach %.1f s'%write(sys.argv[1]+'/BACH.MID',ev,833333))
ev=[]; t=0
A='A2 E3 A3 C4 E4 A4'; E='E2 E3 G#3 E4 G#4 B4'
def mel(s):
    global t
    for x in s.split(): ev.append((t,1,p(x),100)); t+=1
def bar(top,s):                    # a bar of six sixteenths: the right hand's long note over the broken chord
    global t
    if top: ev.append((t,2,p(top),105))
    for i,x in enumerate(s.split()):
        if x!='-': ev.append((t+i,1,p(x),80 if i<3 else 95))
    t+=6
turn='E5 D#5 E5 B4 D5 C5'
for k in 0,1:
    mel('E5 D#5' if k==0 else 'E5 D#5'); mel(turn); bar('A4',A); bar('B4',E); bar('C5','A2 E3 A3 E4'); t-=2
    mel('E5 D#5'); mel(turn); bar('A4',A); bar('B4','E2 E3 G#3 E4 C5 B4'); bar('A4','A2 E3 A3 -'); t-=2
print('elise %.1f s'%write(sys.argv[1]+'/ELISE.MID',ev,720000))
