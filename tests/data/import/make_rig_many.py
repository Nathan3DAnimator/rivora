# rig_many.tlend: a rig like the Auto-Rig Pro's with hundreds of control bones (300; no bone limit now): 3 deform bones
# (Root > Mid > Tip, the LAST ones: 297..299) weight a 3-quad strip, 297 control bones weigh nothing. The importer keeps all
# 300 (nothing pruned) and makes the Skeletal Mesh + an animation (tests import_tlend_rig_many, bones_skin)
import sys
out = sys.argv[1] if len(sys.argv) > 1 else "rig_many.tlend"
L = ["TLENDER 90", "anim 1 250 1 24", "meshes 1", "mesh 8 3"]
for x in range(4):
    L += ["v %d 0 0" % x, "v %d 0 1" % x]
L += ["f 4 0 1 3 2", "t 0 0 0 0 1 0.33 1 0.33 0", "f 4 2 3 5 4", "t 0 0.33 0 0.33 1 0.66 1 0.66 0",
      "f 4 4 5 7 6", "t 0 0.66 0 0.66 1 1 1 1 0",
      "vgroups 3 0", "vg 0 Root", "w 0 1 1 1", "vg 1 Mid", "w 2 1 3 1 4 1 5 1", "vg 2 Tip", "w 6 1 7 1"]
L += ["materials 0", "actions 1", "action 1 0 0 0 0 0 Spin", "fc 4 2", "fb Mid", "k 1 0 0 0 0 0 1", "k 11 0.7071068 0 0 0 0 1",
      "armatures 1", "armature 300 0 0 0 0 0 0"]
def bone(parent, h, t, name):
    L.extend(["bone %d %g %g %g %g %g %g 0 0 0 0 0 0 0 0 0 0 0 %s" % (parent, *h, *t, name), "pose 0 0 0 1 0 0 0 1 1 1"])
bone(-1, (0, 0, -0.5), (0, 0, 0), "c_root")
for i in range(296):
    bone(0, (0, 0.5, 0), (0, 0.5, 0.2), "c_ctrl_%03d" % i)
bone(0, (0, 0, 0), (1, 0, 0), "Root")  # the 3 that deform are the LAST bones (297..299: past a uint8, E4's real-skin test)
bone(297, (1, 0, 0), (2, 0, 0), "Mid")
bone(298, (2, 0, 0), (3, 0, 0), "Tip")
L += ["objects 2 active 0", "o 3 -1 0 0 0 0 0 0 1 1 1 0.8 0.8 0.8 1 0 50 1000 1 1 1 0.100000001 Rig", "slots 0 0 0", "arm 0", "anim -1 1 1 0",
      "o 0 0 0 0 0 0 0 0 1 1 1 0.8 0.8 0.8 1 0 50 1000 1 1 1 0.100000001 Strip", "slots 0 0 0", "modifier 1 0 Armature",
      "collections 2 0 1", "col -1 -1 0 0 0 0 0 1 0 0 0", "coln Scene Collection", "col 0 0 0 0 1 1 0 1 0 0 0", "coln Strip", "cl 1 2", "end"]
open(out, "w", newline="\n").write("\n".join(L) + "\n")
