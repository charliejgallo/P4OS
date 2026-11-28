"""The cast on one sheet, for looking at: heroes and monsters, big."""
import sys
from PIL import Image, ImageDraw, ImageFont
import px, rig, heroes, monsters

def main(out):
    sc = 5
    cells = []
    for name in ('guardian', 'shade', 'witch', 'lamplighter'):
        fn = heroes.CLASSES[name]
        cells.append([fn(rig.idle(1)).render(), fn(rig.walk(1)).render(), fn(rig.attack(2)).render(), fn(rig.cast(2)).render()])
    mon = [[monsters.skeleton(rig.idle(1)).render(), monsters.skeleton(rig.walk(2)).render(),
            monsters.skeleton(rig.attack(2)).render(), monsters.skeleton(rig.death(4)).render()],
           [monsters.rat(0, 'idle').render(), monsters.rat(1, 'move').render(),
            monsters.rat(2, 'attack').render(), monsters.wraith(0).render()],
           [monsters.wraith(2).render(), monsters.wraith(2, 'attack').render(),
            monsters.wraith(3, 'attack').render(), monsters.wraith(4).render()]]
    rows = cells + mon
    W = H = 56
    im = Image.new('RGBA', (W * 4 * sc, H * len(rows) * sc), (22, 19, 28, 255))
    for r, row in enumerate(rows):
        for c, f in enumerate(row):
            im.alpha_composite(px.to_image(f).resize((W * sc, H * sc), Image.NEAREST), (c * W * sc, r * H * sc))
    im.save(out)

main(sys.argv[1])
