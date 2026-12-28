"""Bake original point-to-point roads at 4 m spacing. Positive yaw turns right."""
from math import sin, cos, radians, exp, hypot, pi

# entry, length and signed change of heading in degrees. Ease the ends.
ROADS = [
    (2400, [(112,80,-68),(232,68,54),(372,64,151),(488,72,-116),
            (648,108,-72),(820,64,60),(904,56,-47),(1080,92,93),
            (1252,104,-103),(1400,68,67),(1520,76,-65),(1696,92,-94),
            (1872,84,108),(2024,72,-45),(2180,112,74)]),
    (3000, [(112,108,76),(296,104,-102),(492,76,-157),(656,80,152),
            (840,128,59),(1036,84,-68),(1204,68,160),(1392,76,-156),
            (1548,76,-66),(1732,128,76),(1932,72,151),(2112,72,-160),
            (2296,100,-77),(2440,68,56),(2612,100,-88),(2792,104,72)]),
    (2600, [(144,112,-64),(344,72,55),(480,120,105),(708,124,-106),
            (916,112,55),(1120,112,-94),(1284,76,45),(1468,132,88),
            (1664,108,-81),(1860,104,63),(2060,88,-75),(2200,92,53),(2400,92,-62)])]


def terrain(course, s):
    if course == 0:
        return 2.8*sin(s*.017)+.72*sin(s*.052)+1.2*exp(-((s-305)/10)**2)
    if course == 1:
        return -s*.042+3.4*sin(s*.018)+.7*cos(s*.035)
    return 3.2*sin(s*.014)+1.4*sin(s*.034)


def bake(lines):
    lines.append('#ifdef GPU_RALLY')
    for c,(length,bends) in enumerate(ROADS):
        assert 0 < length <= 3000 and length % 100 == 0
        notes = []
        end = 0
        for start,size,turn in bends:
            assert end <= start and start+size < length and size%4==start%4==0
            end = start+size
            radius = size*.84/abs(radians(turn))
            assert radius > 15
            grade = 0 if abs(turn)>140 else 1+sum(radius>r for r in (24,35,48,66,95))
            notes.append((start,grade,1 if turn>0 else -1))
        notes += [[(284,7,0),(580,8,0),(1360,9,0)],[(420,9,0),(1160,10,0),(2270,9,0)],
                  [(300,11,0),(1080,11,0),(1700,7,0),(2240,11,0)]][c]
        assert len({n[0] for n in notes}) == len(notes)
        assert all(0 <= n[0] < length and 0 <= n[1] < 12 for n in notes)
        lines.append('static const rally_note notes%d[]={' % c)
        lines.extend('    {%d,%d,%d},'%n for n in sorted(notes))
        lines.append('    {%d,12,0},{65535,0,0}};' % length)
        lines.append('static const station route%d[]={' % c)
        x=z=yaw=0.
        samples=[]
        for s in range(0,length+1,4):
            k=0
            for start,size,angle in bends:
                if start<=s<start+size:
                    f=(s-start+2)/size
                    k=radians(angle)*min(1,f*6,(1-f)*6)/(size*5/6)
            width=(3.45,3.8,3.6)[c]+.35*sin(.025*s)
            surface=c
            if c==0 and 576<=s<632: surface,width=3,2.85
            if c==0 and 1320<=s<1432: surface=4
            if c==1 and 1150<=s<1204: surface=0
            if c==2 and (304<=s<364 or 1080<=s<1152 or 2250<=s<2300): surface=5
            assert 2.5<width<5 and abs(k*width)<.4
            assert all(hypot(x-a,z-b)>14 for a,b in samples[:-6]),(c,s,'crossing')
            samples.append((x,z))
            values=[round(x*10),round(z*10),round(terrain(c,s)*100),
                    round(yaw*1000),round(sin(yaw)*127),round(cos(yaw)*127),
                    round(width*50),surface,round(k*1800),round(.018*sin(s*.042)*1000+480*k)]
            assert all(-32768<=v<32768 for v in values[:4])
            assert all(-128<=values[i]<128 for i in [4,5,8,9])
            assert hypot(x-values[0]/10, z-values[1]/10) < .071
            if s:
                dx = (values[0]-last[0])/10
                dz = (values[1]-last[1])/10
                assert 3.85 < hypot(dx,dz) < 4.15
                assert abs(values[2]-last[2]) < 88
            last = values
            lines.append('    {'+','.join(map(str,values))+'},')
            x+=4*sin(yaw+2*k)
            z+=4*cos(yaw+2*k)
            yaw+=4*k
        lines.append('};')
    lines.append('static const stage stages[]={{route0,notes0,2400},{route1,notes1,3000},{route2,notes2,2600}};')
    lines.append('#endif')
