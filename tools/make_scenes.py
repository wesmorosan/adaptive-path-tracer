"""Rebuild the three original, deterministic gallery fixtures. Python 3, no dependencies."""
from math import cos, sin, pi, radians
from pathlib import Path

HERE = Path(__file__).resolve().parents[1] / 'scenes'


def add(a, b):
    return tuple(x + y for x, y in zip(a, b))


def mul(s, a):
    return tuple(s * x for x in a)


class Scene:
    """Collects the lines of a .scene file."""
    def __init__(self, title, eye, target, fov, sky):
        self.lines = ['# ' + title, '# Original procedural scene, R. Morosan / TransportLab project.']
        self.write('camera', *eye, *target, fov)
        self.write('sky', *sky)

    def write(self, *values):
        self.lines.append(' '.join(format(v, '.7g') if isinstance(v, float) else str(v) for v in values))

    def mat(self, name, kind, color, *args):
        self.write('mat', name, kind, *color, *args)

    def ball(self, mat, center, radius):
        self.write('sphere', mat, *center, radius)

    def box(self, mat, low, high):
        self.write('box', mat, *low, *high)

    def tri(self, mat, a, b, c):
        self.write('tri', mat, *a, *b, *c)

    def face(self, mat, a, b, c, d):
        self.tri(mat, a, b, c)
        self.tri(mat, a, c, d)

    def quad(self, mat, a, u, v):
        self.write('quad', mat, *a, *u, *v)

    def cylinder(self, mat, x, z, y0, y1, radius, sides=56, top=None):
        for i in range(sides):
            a, b = 2*pi*i/sides, 2*pi*(i+1)/sides
            p = (x+radius*cos(a), y0, z+radius*sin(a))
            q = (x+radius*cos(b), y0, z+radius*sin(b))
            r, s = (q[0], y1, q[2]), (p[0], y1, p[2])
            self.face(mat, p, s, r, q)
            self.tri(top or mat, (x, y1, z), r, s)
            self.tri(mat, (x, y0, z), p, q)

    def torus(self, mat, center, major, minor, yaw=0, tilt=0, rings=72, sides=20):
        yaw, tilt = radians(yaw), radians(tilt)
        xaxis = (cos(yaw), 0, -sin(yaw))
        yaxis = (sin(yaw)*sin(tilt), cos(tilt), cos(yaw)*sin(tilt))
        zaxis = (sin(yaw)*cos(tilt), -sin(tilt), cos(yaw)*cos(tilt))
        def point(i, j):
            a, b = 2*pi*(i%rings)/rings, 2*pi*(j%sides)/sides
            radial = add(mul(cos(a), xaxis), mul(sin(a), yaxis))
            return add(center, add(mul(major+minor*cos(b), radial), mul(minor*sin(b), zaxis)))
        for i in range(rings):
            for j in range(sides):
                self.face(mat, point(i,j), point(i+1,j), point(i+1,j+1), point(i,j+1))

    def arch(self, mat, cx, base, z, rx, ry, thickness, depth, segments=32):
        # Elliptical archivolt with inward-facing soffit and two cut ends.
        def point(a, dz, t):
            return (cx + (rx+t)*cos(a), base+(ry+t)*sin(a), z+dz)
        for i in range(segments):
            a, b = pi*i/segments, pi*(i+1)/segments
            for u, v in [((0,0),(0,thickness)), ((0,thickness),(depth,thickness)),
                         ((depth,thickness),(depth,0)), ((depth,0),(0,0))]:
                self.face(mat, point(a,*u), point(a,*v), point(b,*v), point(b,*u))
        self.face(mat, point(0,0,0),point(0,depth,0),point(0,depth,thickness),point(0,0,thickness))
        self.face(mat, point(pi,0,0),point(pi,0,thickness),point(pi,depth,thickness),point(pi,depth,0))

    def save(self, filename):
        HERE.mkdir(parents=True, exist_ok=True)
        (HERE / filename).write_text('\n'.join(self.lines)+'\n', encoding='utf-8')


def optics():
    """Lens atelier."""
    s = Scene('01 / Lens atelier — compact key, smooth dielectric and matte limestone',
              (3.4,3.55,7.65), (0,.87,-.16), 32, (.012,.016,.018))
    for name,color in [('chalk',(.72,.67,.54)),('plinth',(.51,.42,.29)),('sable',(.13,.135,.11)),
                       ('sage',(.116,.205,.168)),('flute',(.15,.239,.193)),('clay',(.58,.14,.064)),
                       ('carbon',(.038,.044,.039)),('ivory',(.81,.69,.49))]:
        s.mat(name,'diffuse',color)
    s.mat('brass','metal',(.86,.56,.22),.23)
    s.mat('glass','glass',(.997,.999,1.0),1.52)
    s.mat('key','emit',(96,87,68)); s.mat('fill','emit',(2.30,2.75,3.28))
    s.box('sable',(-13,-.42,-8),(13,-.33,10))
    s.box('sage',(-13,-.33,-4.52),(13,7.5,-4.32))
    # Fluted plaster backdrop. Shallow ribs create parallax and catch the compact key.
    for i in range(-28,29):
        x = i*.295
        s.box('flute',(x,-.32,-4.316),(x+.057,5.6,-4.21))
    s.cylinder('plinth',0,0,-.335,.02,3.50,96)
    s.cylinder('brass',0,0,.022,.042,3.505,96)
    s.cylinder('chalk',0,0,.043,.115,3.52,100)
    s.ball('glass',(.37,1.115,.50),1.)
    s.torus('brass',(-1.82,1.21,-.50),.85,.115,19,-8)
    s.cylinder('clay',-1.82,-.50,.116,.40,.65,64)
    s.cylinder('ivory',1.80,-1.15,.116,.34,.68,60)
    s.cylinder('clay',1.80,-1.15,.341,.88,.59,60)
    s.ball('carbon',(1.80,1.20,-1.15),.32)
    s.ball('clay',(-2.01,.388,.63),.27)
    s.quad('key',(-1.48,4.85,-1.88),(.53,0,0),(0,0,.53))
    s.quad('fill',(1.4,4.4,2.4),(2.2,0,0),(0,0,1.3))
    s.save('lens_atelier.scene')


def concourse():
    """Lantern concourse."""
    s = Scene('02 / Lantern concourse — 96 independently positioned luminous panels',
              (1.34,1.58,8.35), (-.37,1.48,-5.7), 52, (0,0,0))
    for name,color in [('ivory',(.68,.62,.49)),('stone',(.40,.39,.33)),('ink',(.033,.050,.055)),
                       ('rail',(.095,.16,.15)),('paver',(.32,.33,.31)),('edge',(.17,.18,.165)),
                       ('oak',(.42,.21,.095)),('oxide',(.53,.19,.075)),('trim',(.47,.37,.22))]:
        s.mat(name,'diffuse',color)
    s.mat('bronze','metal',(.70,.40,.16),.32); s.mat('iron','metal',(.32,.36,.34),.35)
    lamps=[(21,11.0,4.5),(19,15,9.5),(4.5,13,16.0),(11,17,18)]
    for i,c in enumerate(lamps): s.mat('lamp'+str(i),'emit',c)
    s.box('edge',(-5.3,-.25,-17),(5.3,-.05,10))
    # Staggered large stone pavers and continuous brass inlay at each aisle edge.
    for row in range(21):
        z=-16.95+row*1.35
        for k in range(-3,4):
            x=k*1.68 + (row%2)*.84
            s.box('paver',(x-.828,-.049,z),(x+.828,-.019,z+1.336))
    for sign in (-1,1):
        x=sign*2.93
        s.box('bronze',(x-.012,-.018,-16.9),(x+.012,-.006,9.7))
        s.box('rail',(sign*4.8-.13,-.04,-17),(sign*4.8+.13,3.84,10))
        s.box('trim',(sign*4.64-.03,1.0,-17),(sign*4.64+.03,1.075,10))
    s.box('ink',(-5.3,5.86,-17),(5.3,6.12,10)); s.box('rail',(-5.15,-.03,-17.25),(5.15,5.85,-17.02))
    s.box('oxide',(-1.36,-.02,-17),(1.36,3.52,-16.93))
    s.torus('bronze',(0,2.41,-16.84),.60,.07,0,0,48,12)
    for i in range(8):
        z=4.62-i*2.78
        s.arch('ivory',0,1.25,z,4.13,3.60,.28,.39)
        s.arch('bronze',0,1.25,z+.397,4.18,3.64,.045,.045)
        for sign in [-1,1]:
            x=sign*4.27
            s.box('ivory',(x-.14,-.02,z),(x+.14,1.26,z+.39))
            s.box('stone',(x-.19,-.021,z-.035),(x+.19,.42,z+.424))
            # Two vertical wall sconces flanking the arch at each station.
            for j,y in enumerate([1.51,2.36]):
                x=sign*4.648
                s.box('bronze',(x-.016,y-.065,z+.76),(x+.016,y+.54,z+1.00))
                if sign==1: a,u=(x-.020,y,z+.80),(0,0,.155)
                else: a,u=(x+.020,y,z+.955),(0,0,-.155)
                s.quad('lamp'+str((i//2+j+(sign==1))%4),a,u,(0,.405,0))
        # Eight luminous slats under each elliptical ring, tilted toward the aisle.
        for k,ang in enumerate([16,35,55,77,103,125,145,164]):
            theta=radians(ang); x=4.107*cos(theta); y=1.25+3.578*sin(theta)
            tangent=(-.30*sin(theta),.30*cos(theta),0)
            a=(x-tangent[0]/2,y-tangent[1]/2,z-.38)
            s.quad('lamp'+str((i//2 + (k>=4)*2 + (k%3==0))%4), a, (0,0,.72), tangent)
    # Benches on opposite sides at varied depths provide real occluders.
    for x,z in [(-2.9,1.7),(2.8,-2.8),(-2.9,-6.8),(2.9,-10.6),(-2.8,-14.5)]:
        for dz in [-.73,.73]:
            s.box('iron',(x-.36,-.02,z+dz-.081),(x+.36,.43,z+dz+.081))
        for dx in [-.29,-.10,.10,.29]:
            s.box('oak',(x+dx-.084,.44,z-1.04),(x+dx+.084,.535,z+1.04))
    s.save('lantern_concourse.scene')


def court():
    """Prism court."""
    s = Scene('03 / Prism court — focused glass transport next to a 45-cell light wall',
              (2.26,2.95,8.85), (.0,.99,-.35), 39, (.009,.014,.017))
    for name,color in [('bone',(.72,.64,.48)),('warm',(.47,.40,.29)),('stone',(.33,.31,.26)),
                       ('oxide',(.51,.18,.095)),('teal',(.055,.185,.17)),('seam',(.084,.11,.10)),
                       ('grille',(.21,.17,.12)),('chalk',(.76,.71,.59))]:
        s.mat(name,'diffuse',color)
    s.mat('glass','glass',(.997,.999,1.),1.52); s.mat('brass','metal',(.84,.52,.19),.19)
    s.mat('pewter','metal',(.67,.70,.65),.23); s.mat('key','emit',(104,95,82))
    s.mat('soft','emit',(2.1,2.5,2.9))
    for i,c in enumerate([(10.8,4.3,1.2),(9.0,6.5,3.2),(1.65,7.5,7.9),(6.1,9.3,7.7)]):
        s.mat('cell'+str(i),'emit',c)
    s.box('stone',(-8,-.4,-5.6),(8,-.02,9)); s.box('teal',(-8,-.02,-4.73),(8,6,-4.51))
    s.box('warm',(-12,-.02,-4.505),(-.57,5.08,-4.492))
    s.box('teal',(-7.24,-.02,-4.49),(-7.07,5.7,8))
    # Staggered wall joints in the solid half of the rear elevation.
    for row in range(5):
        for col in range(5):
            x=-7.19+1.46*col-.73*(row%2); y=.99*row-.01
            s.box('bone',(x,y,-4.50),(min(x+1.445,-.57),y+.98,-4.40))
    for x in [-5.2,-4.84,-4.48,-4.12]:
        s.box('warm',(x,-.01,-4.38),(x+.11,4.91,-4.22))
    # Lightwall has deep vertical fins; receiver points see different subsets of cells.
    s.box('seam',(-.38,.34,-4.485),(5.01,3.68,-4.36))
    for j in range(5):
        for i in range(9):
            x=-.23+i*.575; y=.56+j*.59; z=-4.31+.075*(i%3)
            index=[[0,1,1,2,2,3,2,1,0],[1,0,1,1,2,3,3,2,1]][j%2][i]
            s.quad('cell'+str(index),(x,y,z),(.32,0,0),(0,.31,0))
    for i in range(10):
        x=-.40+i*.58
        s.box('grille',(x,.31,-4.355),(x+.047,3.61,-4.01+.095*(i%3)))
    for j in range(6):
        y=.43+j*.594
        s.box('grille',(-.36,y,-4.35),(4.94,y+.033,-4.075))
    # Clear landing surface extends into the foreground and captures the caustic.
    s.cylinder('warm',-1.45,.03,-.019,.13,2.35,84)
    s.cylinder('chalk',-1.45,.03,.131,.223,2.35,84)
    s.ball('glass',(-1.47,1.093,.01),.87)
    # A closed triangular prism gives the neighboring portion of the receiver a distinct ray family.
    a,b,c=(-.56,.225,.26),(.33,.225,.26),(-.10,.99,.26)
    d,e,f=(a[0],a[1],-.49),(b[0],b[1],-.49),(c[0],c[1],-.49)
    s.tri('glass',a,b,c); s.tri('glass',d,f,e)
    s.face('glass',a,d,e,b); s.face('glass',b,e,f,c); s.face('glass',c,f,d,a)
    s.box('oxide',(.94,-.019,-1.26),(3.55,.40,.25))
    s.box('bone',(.83,.402,-1.36),(3.67,.497,.35))
    s.torus('brass',(1.86,1.41,-.57),.75,.175,-13,4,64,18)
    s.ball('pewter',(2.99,.85,-.37),.35)
    s.cylinder('teal',-3.57,-1.38,-.015,.78,.40,48)
    s.ball('oxide',(-3.57,1.05,-1.38),.27)
    s.quad('key',(-2.58,4.68,-1.50),(.51,0,0),(0,0,.51))
    s.quad('soft',(2.1,4.55,.9),(1.8,0,0),(0,0,1.0))
    s.save('prism_court.scene')


if __name__ == '__main__':
    optics(); concourse(); court()
