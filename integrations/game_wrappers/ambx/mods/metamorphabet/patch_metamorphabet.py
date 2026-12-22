r"""Add amBX hooks to the user's own copy of Metamorphabet.

The game is Adobe AIR; its code is in _content.swf. This script uses JPEXS (ffdec-cli.jar,
https://github.com/jindrapetrik/jpexs-decompiler) to take four classes out of the user's SWF,
adds our hook lines to them, and puts them back:

  soundEngine.SoundCoordinator   every sound the game plays  -> "E", "R" and "S" lines
  alphabet.module.phase.Phase    every animation phase start -> "P" lines
  util.touch.TouchHandler        grabbing / letting go of a part -> "G <part>", "U <part>"
  util.touch.TouchStage          every press, and drag speed  -> "T", "D <speed>"
  G.flowers.GardenFlower         the plucked flower's colour  -> "C <rrggbb>" before its pluck
  Q.$_Q                          the quake's real shake       -> "R hook.quake <0..1>"
  T.danglers.TambourineDangler   the tambourine's vibration   -> "R hook.tambourine <0..1>"
  F.fan.Fan                      the propeller's blow strength -> "R hook.fan <0..1>"
  P.PinWheelHandler              the pinwheel's spin speed    -> "R hook.pinwheel <0..1>"
  E.LetterShapeManager           the E's tremble (its roar)   -> "R hook.tremble <0..1>"
  N.NeckHandler                  the nose jolting the neck    -> "R hook.jolt <0..1>"

The lines go to 127.0.0.1:37771, where the mod's shim listens: dinput8.dll beside
Metamorphabet.exe (built from shim/), which runs the fx in amBX\ and sends lights, fans and
rumble straight to the OpenRGB plugin through the SDK server. The game keeps running normally
without it (the hook retries every 3 s, quietly).
Only our hook code lives here; the game's own code is read from the user's copy at run time
and never stored.

Needs Python 3, Java and JPEXS (free). Usage, from the game's folder with the mod's files in it:
  python patch_metamorphabet.py
         [--ffdec <ffdec-cli.jar>] where JPEXS is, if it is not found by itself
         [--game <Metamorphabet folder>] when this script is somewhere else
         [--copy-to <folder>]   patch a copy of the game instead of the install
         [--shim <dinput8.dll>] the built shim (default: beside this script, else build_shims.ps1's)
         [--mod-only]           only copy the shim and amBX\ fx folder (SWF already patched)
         [--restore]            put the original _content.swf back and take the mod out
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile

PORT = 37771
MARK = "/* amBX hook */"

SC_IMPORTS = """   import flash.net.Socket;
   import flash.events.Event;
   import flash.events.IOErrorEvent;
   import flash.events.SecurityErrorEvent;
   import flash.utils.getTimer;
   import flash.utils.getQualifiedClassName;
"""

SC_MEMBERS = """
      """ + MARK + """
      private static var _ambxSock:Socket;
      private static var _ambxNextTry:int = 0;
      private static var _ambxQueue:Array = [];
      private static var _ambxRollLast:Object = {};

      public static function ambxSend(line:String) : void
      {
         try
         {
            if(_ambxSock != null && _ambxSock.connected)
            {
               _ambxSock.writeUTFBytes(line + "\\n");
               _ambxSock.flush();
               return;
            }
            if(_ambxQueue.length < 64)
            {
               _ambxQueue.push(line);
            }
            var now:int = getTimer();
            if(now < _ambxNextTry)
            {
               return;
            }
            _ambxNextTry = now + 3000;
            if(_ambxSock == null)
            {
               _ambxSock = new Socket();
               _ambxSock.addEventListener(flash.events.Event.CONNECT,ambxOnConnect);
               _ambxSock.addEventListener(flash.events.IOErrorEvent.IO_ERROR,ambxQuiet);
               _ambxSock.addEventListener(flash.events.SecurityErrorEvent.SECURITY_ERROR,ambxQuiet);
               _ambxSock.addEventListener(flash.events.Event.CLOSE,ambxQuiet);
            }
            _ambxSock.connect("127.0.0.1",%d);
         }
         catch(e:Error)
         {
         }
      }

      private static function ambxOnConnect(e:flash.events.Event) : void
      {
         try
         {
            while(_ambxQueue.length > 0)
            {
               _ambxSock.writeUTFBytes(String(_ambxQueue.shift()) + "\\n");
            }
            _ambxSock.flush();
         }
         catch(e2:Error)
         {
         }
      }

      public static function ambxObj(kind:String, o:Object) : void
      {
         try
         {
            var n:String = getQualifiedClassName(o);
            ambxSend(kind + " " + n.substr(n.lastIndexOf(":") + 1));
         }
         catch(e3:Error)
         {
         }
      }

      private static var _ambxValLast:Object = {};

      /* a value the game itself computes (shake, blow), as a sustained "R hook.<name>" line:
         at most every 50 ms per name, and only while it is above zero */
      public static function ambxValue(name:String, v:Number) : void
      {
         try
         {
            if(!(v > 0.01))
            {
               return;
            }
            var t:int = getTimer();
            if(_ambxValLast[name] > t - 50)
            {
               return;
            }
            _ambxValLast[name] = t;
            ambxSend("R hook." + name + " " + Math.min(1,v).toFixed(3));
         }
         catch(e4:Error)
         {
         }
      }

      private static function ambxQuiet(e:flash.events.Event) : void
      {
         _ambxQueue = [];
      }
""" % PORT

SC_HOOKS = [
    (r"public static function activateSet\(param1:String\) : void",
     'ambxSend("S " + param1); ' + MARK),
    (r"public static function fireEvent\(param1:String, param2:Number\) : Array",
     'ambxSend("E " + param1 + " " + param2); ' + MARK),
    (r"public static function sustainRollingEvent\(param1:String, param2:Number, param3:int = 0\) : Array",
     'var _ambxT:int = getTimer(); if(!(_ambxRollLast[param1] > _ambxT - 100)) { _ambxRollLast[param1] = _ambxT; '
     'ambxSend("R " + param1 + " " + param2); } ' + MARK),
]

PHASE_MEMBER = "\n      private var _ambxLen:Number; " + MARK + "\n"
PHASE_HOOKS = [
    (r"public function Phase\(param1:String, param2:Number, param3:Function, param4:Function, param5:Function, param6:Boolean\)",
     "this._ambxLen = param2; " + MARK),
    (r"public function begin\(\) : void",
     'soundEngine.SoundCoordinator.ambxSend("P " + this._name + " " + this._ambxLen); ' + MARK),
]


TH_HOOKS = [
    (r"protected function onTouch\(param1:TouchVector\) : void",
     'soundEngine.SoundCoordinator.ambxObj("G",this._touchSpace); ' + MARK),
    (r"protected function onRelease\(param1:TouchVector\) : void",
     'soundEngine.SoundCoordinator.ambxObj("U",this._touchSpace); ' + MARK),
]

# drag speed: screen widths per second over each 100 ms, halved and capped at 1
TS_MEMBERS = """
      private var _ambxDown:Boolean = false; """ + MARK + """
      private var _ambxDist:Number = 0;
      private var _ambxLast:int = 0;
"""
TS_HOOKS = [
    (r"public function mouseDown\(param1:Event = null\) : void",
     'this._ambxDown = true; this._ambxDist = 0; soundEngine.SoundCoordinator.ambxSend("T"); ' + MARK),
    (r"public function mouseUp\(param1:Event = null\) : void",
     'this._ambxDown = false; ' + MARK),
]
TS_AFTER = ("this.mouseTouch.y = _loc2_.y;",
    'if(this._ambxDown && stage != null) { var _ambxV:Point = this.mouseTouch.getGlobalVel(); '
    'this._ambxDist += Math.sqrt(_ambxV.x * _ambxV.x + _ambxV.y * _ambxV.y); var _ambxT:int = getTimer(); '
    'if(_ambxT >= this._ambxLast + 100) { var _ambxS:Number = Math.min(1, this._ambxDist / Math.max(1, stage.stageWidth) '
    '* 1000 / Math.max(50, _ambxT - this._ambxLast) / 2); this._ambxLast = _ambxT; this._ambxDist = 0; '
    'if(_ambxS > 0.01) { soundEngine.SoundCoordinator.ambxSend("D " + _ambxS.toFixed(3)); } } } ' + MARK)


GF_MEMBER = "\n      private var _ambxCol:int = 0; " + MARK + "\n"
GF_HOOKS = [
    (r"public function config\(param1:int, param2:int, param3:int, param4:int, param5:int, param6:BezierPath, param7:BezierPath, param8:BezierPath\) : void",
     "this._ambxCol = param2; " + MARK),
]
GF_BEFORE = ("fireSound(this._pluckSoundKey);",
    'soundEngine.SoundCoordinator.ambxSend("C " + this._ambxCol.toString(16)); ' + MARK + " ")


# the quake: rumbleVel is the letter's shake per frame (about 0..4 at full build-up)
Q_AFTER = ("this.rumblePos = addPoints(this.rumblePos,this.rumbleVel);",
    'soundEngine.SoundCoordinator.ambxValue("quake", Math.sqrt(this.rumbleVel.x * this.rumbleVel.x + '
    'this.rumbleVel.y * this.rumbleVel.y) / 3); ' + MARK)
# the tambourine: _loc6_ is the vibration's strength, 1 at the hit, easing to 0 over 1.5 s
T_AFTER = ("_loc6_ = easeIn(1 - this._vibrateCounter.getProg());",
    'soundEngine.SoundCoordinator.ambxValue("tambourine", _loc6_); ' + MARK)
# the F's propeller: blowStrength eases 0..1 as it spins up and down
F_AFTER = ("this.blowStrength += _loc3_;",
    'soundEngine.SoundCoordinator.ambxValue("fan", this.blowStrength); ' + MARK)

# the pinwheel: _spinVel is its turn per frame; the game's own sound uses x10 as its level
P_AFTER = ("this._spin += this._spinVel;",
    'soundEngine.SoundCoordinator.ambxValue("pinwheel", Math.abs(this._spinVel) * 10); ' + MARK)
# the E's tremble: size x speed of the shake; the roar (0.02 x 0.3) is 1, the open-mouth
# breathing (0.01 x 0.05) about 0.08
E_AFTER = ("this.trembleOsc += this.currPhase.trembleRate;",
    'soundEngine.SoundCoordinator.ambxValue("tremble", this.currPhase.trembleMag * this.currPhase.trembleRate / 0.006); ' + MARK)
# the N's neck: the nose pushes it every frame while it inflates or deflates (0.002 = full)
N_AFTER = ("this._spine.setNodeAngleVel(2,param1);",
    'soundEngine.SoundCoordinator.ambxValue("jolt", Math.abs(param1) / 0.002); ' + MARK)


def insert_before(src, anchor, code):
    if src.count(anchor) != 1:
        raise SystemExit("could not find: " + anchor + " (different game version?)")
    i = src.index(anchor)
    return src[:i] + code + src[i:]


def insert_after(src, anchor, code):
    if src.count(anchor) != 1:
        raise SystemExit("could not find: " + anchor + " (different game version?)")
    i = src.index(anchor) + len(anchor)
    return src[:i] + " " + code + src[i:]


def insert_at_body_start(src, signature, code):
    m = re.search(signature + r"\s*\n(\s*)\{\n", src)
    if not m:
        raise SystemExit("could not find: " + signature + " (different game version?)")
    indent = m.group(1) + "   "
    return src[: m.end()] + indent + code + "\n" + src[m.end():]


def insert_class_members(src, class_name, members):
    m = re.search(r"public class " + class_name + r"\b[^\n]*\n\s*\{\n", src)
    if not m:
        raise SystemExit("could not find class " + class_name)
    return src[: m.end()] + members + src[m.end():]


def insert_imports(src, package, imports):
    m = re.search(r"package " + re.escape(package) + r"\s*\n\{\n", src)
    if not m:
        raise SystemExit("could not find package " + package)
    return src[: m.end()] + imports + src[m.end():]


def patch_sound_coordinator(src):
    src = insert_imports(src, "soundEngine", SC_IMPORTS)
    src = insert_class_members(src, "SoundCoordinator", SC_MEMBERS)
    for sig, code in SC_HOOKS:
        src = insert_at_body_start(src, sig, code)
    return src


def patch_phase(src):
    src = insert_imports(src, "alphabet.module.phase", "   import soundEngine.SoundCoordinator;\n")
    src = insert_class_members(src, "Phase", PHASE_MEMBER)
    for sig, code in PHASE_HOOKS:
        src = insert_at_body_start(src, sig, code)
    return src


def patch_touch_handler(src):
    src = insert_imports(src, "util.touch", "   import soundEngine.SoundCoordinator;\n")
    for sig, code in TH_HOOKS:
        src = insert_at_body_start(src, sig, code)
    return src


def patch_touch_stage(src):
    src = insert_imports(src, "util.touch", "   import soundEngine.SoundCoordinator;\n   import flash.utils.getTimer;\n")
    src = insert_class_members(src, "TouchStage", TS_MEMBERS)
    for sig, code in TS_HOOKS:
        src = insert_at_body_start(src, sig, code)
    return insert_after(src, *TS_AFTER)


def patch_garden_flower(src):
    src = insert_imports(src, "G.flowers", "   import soundEngine.SoundCoordinator;\n")
    src = insert_class_members(src, "GardenFlower", GF_MEMBER)
    for sig, code in GF_HOOKS:
        src = insert_at_body_start(src, sig, code)
    return insert_before(src, *GF_BEFORE)


def patch_value(package, anchor):
    def fn(src):
        src = insert_imports(src, package, "   import soundEngine.SoundCoordinator;\n")
        return insert_after(src, *anchor)
    return fn


CLASSES = [  # class, path under scripts/, patch function
    ("soundEngine.SoundCoordinator", "soundEngine/SoundCoordinator.as", patch_sound_coordinator),
    ("alphabet.module.phase.Phase", "alphabet/module/phase/Phase.as", patch_phase),
    ("util.touch.TouchHandler", "util/touch/TouchHandler.as", patch_touch_handler),
    ("util.touch.TouchStage", "util/touch/TouchStage.as", patch_touch_stage),
    ("G.flowers.GardenFlower", "G/flowers/GardenFlower.as", patch_garden_flower),
    ("Q.$_Q", "Q/$_Q.as", patch_value("Q", Q_AFTER)),
    ("T.danglers.TambourineDangler", "T/danglers/TambourineDangler.as", patch_value("T.danglers", T_AFTER)),
    ("F.fan.Fan", "F/fan/Fan.as", patch_value("F.fan", F_AFTER)),
    ("P.PinWheelHandler", "P/PinWheelHandler.as", patch_value("P", P_AFTER)),
    ("E.LetterShapeManager", "E/LetterShapeManager.as", patch_value("E", E_AFTER)),
    ("N.NeckHandler", "N/NeckHandler.as", patch_value("N", N_AFTER)),
]


def run(cmd):
    try:
        r = subprocess.run(cmd, capture_output=True, text=True)
    except FileNotFoundError:
        raise SystemExit(cmd[0] + " not found: install Java first (JPEXS needs it)")
    if r.returncode != 0:
        print(r.stdout[-2000:], r.stderr[-2000:])
        raise SystemExit("failed: " + " ".join(cmd[:4]))
    return r.stdout


HERE = os.path.dirname(os.path.realpath(__file__))
SHIM_MARK = b"metamorphabet_ambx"  # our dinput8.dll carries this; never touch any other


def first_file(paths):
    return next((p for p in paths if p and os.path.isfile(p)), None)


def find_ffdec():
    """ffdec-cli.jar beside this script, in an "ffdec" folder there, or where its installer puts it."""
    programs = [os.environ.get(v) for v in ("ProgramFiles(x86)", "ProgramFiles")]
    return first_file([os.path.join(HERE, "ffdec-cli.jar"), os.path.join(HERE, "ffdec", "ffdec-cli.jar")]
                      + [os.path.join(p, "FFDec", "ffdec-cli.jar") for p in programs if p])


def install_mod(game, shim):
    if os.path.isfile(os.path.join(game, "dinput8.dll")) and os.path.normcase(os.path.realpath(game)) == os.path.normcase(HERE):
        return  # run from the game's folder: the mod's files are already there
    if not os.path.exists(shim):
        raise SystemExit("no shim at " + shim + " (run build_shims.ps1 first)")
    dst = os.path.join(game, "dinput8.dll")
    if os.path.exists(dst) and SHIM_MARK not in open(dst, "rb").read():
        raise SystemExit(dst + " is not ours; not replacing it")
    shutil.copy2(shim, dst)
    mod = os.path.join(game, "amBX")
    src = os.path.join(HERE, "amBX")
    for root, _, files in os.walk(src):
        out = os.path.join(mod, os.path.relpath(root, src))
        os.makedirs(out, exist_ok=True)
        for f in files:
            if f.endswith(".fx"):
                shutil.copy2(os.path.join(root, f), os.path.join(out, f))
    print("installed", dst, "and", mod)


def remove_mod(game):
    dst = os.path.join(game, "dinput8.dll")
    if os.path.exists(dst) and SHIM_MARK in open(dst, "rb").read():
        os.remove(dst)
        print("removed", dst)
    mod = os.path.join(game, "amBX")
    if os.path.isdir(mod):
        shutil.rmtree(mod)
        print("removed", mod)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--game", default=HERE, help="the Metamorphabet folder (default: where this script is)")
    ap.add_argument("--ffdec", default=find_ffdec(), help="path to ffdec-cli.jar (JPEXS)")
    ap.add_argument("--copy-to", help="copy the game here and patch the copy")
    ap.add_argument("--restore", action="store_true")
    ap.add_argument("--shim", default=first_file([
        os.path.join(HERE, "dinput8.dll"),
        os.path.join(HERE, "..", "..", "..", "out", "dist", "ambx", "metamorphabet", "x86", "dinput8.dll")]) or "dinput8.dll")
    ap.add_argument("--mod-only", action="store_true")
    a = ap.parse_args()

    game = a.game
    if not os.path.exists(os.path.join(game, "_content.swf")):
        raise SystemExit("no _content.swf in " + game + ": put this script in the Metamorphabet folder, or pass --game")
    if a.copy_to:
        if not os.path.exists(os.path.join(a.copy_to, "Metamorphabet.exe")):
            print("copying game to", a.copy_to)
            shutil.copytree(game, a.copy_to, dirs_exist_ok=True)
        game = a.copy_to
    swf = os.path.join(game, "_content.swf")
    orig = swf + ".orig"

    if a.restore:
        if not os.path.exists(orig):
            raise SystemExit("no backup to restore (" + orig + ")")
        shutil.copy2(orig, swf)
        print("restored", swf)
        remove_mod(game)
        return 0
    if a.mod_only:
        install_mod(game, a.shim)
        return 0
    if not a.ffdec or not os.path.exists(a.ffdec):
        raise SystemExit("JPEXS not found: get it from https://github.com/jindrapetrik/jpexs-decompiler/releases, "
                         "or pass --ffdec <path to ffdec-cli.jar>")
    if not os.path.exists(orig):
        shutil.copy2(swf, orig)  # keep the original once
    with tempfile.TemporaryDirectory() as tmp:
        run(["java", "-jar", a.ffdec, "-selectclass", ",".join(c[0] for c in CLASSES), "-export", "script", tmp, orig])
        replace = []
        for cls, rel, fn in CLASSES:
            path = os.path.join(tmp, "scripts", *rel.split("/"))
            src = open(path, encoding="utf-8").read()
            if MARK in src:
                raise SystemExit("backup is already patched; restore the original first")
            open(path, "w", encoding="utf-8").write(fn(src))
            replace += [cls, path]
        out = os.path.join(tmp, "_content.swf")
        run(["java", "-jar", a.ffdec, "-replace", orig, out] + replace)
        shutil.copy2(out, swf)
    print("patched", swf, "(original kept as _content.swf.orig; --restore puts it back)")
    install_mod(game, a.shim)
    return 0


if __name__ == "__main__":
    sys.exit(main())
