r"""Add amBX hooks to the user's own copy of Metamorphabet.

The game is Adobe AIR; its code is in _content.swf. This script uses JPEXS (ffdec-cli.jar,
https://github.com/jindrapetrik/jpexs-decompiler) to take some classes out of the user's SWF,
adds our hook lines to them (HOOKS below), and puts them back. The game then tells the mod:

  every sound it plays, every animation phase, every letter    "E", "R", "S", "P"
  where the player presses, moves and lets go, and of what     "T", "X", "L", "G", "U", "D"
  where on the screen a thing is, and in which colour          "A", "C" before its event
  things that move: birds, bugs, sun, elephant, balls ...      "M hook.<name>"
  values the game works out: shakes, blowing, inflating        "R hook.<name>"
  the real background colour, when the scene changes it        "B"

shim/meta_shim.cpp has the exact format.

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

# What every hook uses. In the hooks below SC stands for this class.
SENDER = """
      private static var _ambxSock:Socket;
      private static var _ambxNextTry:int = 0;
      private static var _ambxQueue:Array = [];
      private static var _ambxLast:Object = {};
      private static var _ambxSeen:Object = {};
      private static var _ambxIds:Dictionary = new Dictionary(true);
      private static var _ambxNumIds:int = 0;
      private static var _ambxCols:Dictionary = new Dictionary(true);
      private static var _ambxBg:int = -1;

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

      private static function ambxQuiet(e:flash.events.Event) : void
      {
         _ambxQueue = [];
      }

      /* true at most once per ms for this name */
      private static function ambxDue(name:String, ms:int) : Boolean
      {
         var t:int = getTimer();
         if(_ambxLast[name] > t - ms)
         {
            return false;
         }
         _ambxLast[name] = t;
         return true;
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

      /* a value the game itself works out, as a sustained event while it is above zero */
      public static function ambxValue(name:String, v:Number) : void
      {
         if(v > 0.01 && ambxDue(name,50))
         {
            ambxSend("R hook." + name + " " + Math.min(1,v).toFixed(3));
         }
      }

      /* Where something is on the screen, as "x y" from -1 to 1. p is a point in o: a flat one, one
         of the game's 3D points, "mid" for the middle of o, or nothing for o's own anchor.
         Without o, p is on the screen already. */
      private static function ambxPlace(thing:Object, p:Object) : Point
      {
         var o:DisplayObject = thing as DisplayObject;
         var pt:Point = null;
         if(p is Point)
         {
            pt = p as Point;
         }
         else if(p == "mid" || p == null && !("anchorPoint" in o))
         {
            var r:Rectangle = o.getBounds(o);
            pt = new Point(r.x + r.width / 2,r.y + r.height / 2);
         }
         else
         {
            var a:Object = p == null ? o["anchorPoint"] : p;
            pt = new Point(a.vx,a.vy);
         }
         if(o != null)
         {
            pt = FrameBounds.localToFrameSpace(o,pt);
         }
         return new Point(pt.x / FrameBounds.width * 2 - 1,pt.y / FrameBounds.height * 2 - 1);
      }

      /* a point x game units right of the middle, y of the way down the screen */
      public static function ambxFrame(x:Number, y:Number) : Point
      {
         return new Point(FrameBounds.width / 2 + x,FrameBounds.height * y);
      }

      /* the next event is here */
      public static function ambxAt(o:Object, p:Object = null) : void
      {
         try
         {
            var at:Point = ambxPlace(o,p);
            ambxSend("A " + at.x.toFixed(3) + " " + at.y.toFixed(3));
         }
         catch(e4:Error)
         {
         }
      }

      /* the next events are about something in this colour: a number, or an object whose colour
         was kept earlier */
      public static function ambxCol(c:Object) : void
      {
         var n:Object = c is int ? c : _ambxCols[c];
         ambxSend(n == null ? "C" : "C " + uint(n).toString(16));
      }

      public static function ambxKeep(o:Object, c:int) : void
      {
         _ambxCols[o] = c;
      }

      /* A moving thing: hook.<name>, or hook.<name>.<number> when id says which one it is. v is
         how strong; without it, how fast it moves over the screen. */
      public static function ambxTrack(name:String, id:Object, v:Number, o:Object, p:Object = null) : void
      {
         try
         {
            if(id != null)
            {
               if(_ambxIds[id] == null)
               {
                  _ambxIds[id] = ++_ambxNumIds;
               }
               name = name + "." + _ambxIds[id];
            }
            if(!ambxDue(name,40))
            {
               return;
            }
            var at:Point = ambxPlace(o,p);
            if(v < 0)
            {
               var t:int = getTimer();
               var was:Object = _ambxSeen[name];
               v = 0;
               if(was != null && t > was.t && t - was.t < 500)
               {
                  v = Point.distance(at,was.at) * 1000 / (t - was.t) / 3;
                  v = was.v + (Math.min(1,v) - was.v) * 0.5;
               }
               _ambxSeen[name] = {"t":t, "at":at, "v":v};
            }
            var c:Object = _ambxCols[id == null ? o : id];
            if(c == null)
            {
               c = _ambxCols[o];
            }
            ambxSend("M hook." + name + " " + Math.min(1,v).toFixed(3) + " " + at.x.toFixed(3) + " " + at.y.toFixed(3) + (c == null ? "" : " " + uint(c).toString(16)));
         }
         catch(e5:Error)
         {
         }
      }

      /* the background colour now */
      public static function ambxBack(c:int) : void
      {
         if(c != _ambxBg && ambxDue("bg",60))
         {
            _ambxBg = c;
            ambxSend("B " + uint(c).toString(16));
         }
      }

      /* the finger: T pressed, X moved */
      public static function ambxTouch(kind:String, x:Number, y:Number) : void
      {
         if(kind == "T" || ambxDue("touch",40))
         {
            ambxSend(kind + " " + (x / FrameBounds.width * 2 - 1).toFixed(3) + " " + (y / FrameBounds.height * 2 - 1).toFixed(3));
         }
      }
""" % PORT

# drag speed: screen widths per second over each 100 ms, halved and capped at 1
TOUCH_MEMBERS = """
      private var _ambxDown:Boolean = false;
      private var _ambxDist:Number = 0;
      private var _ambxAt:int = 0;
"""
TOUCH_STEP = (
    'if(this._ambxDown) { SC.ambxTouch("X",this.mouseTouch.x,this.mouseTouch.y); '
    'var _ambxV:Point = this.mouseTouch.getGlobalVel(); this._ambxDist += Math.sqrt(_ambxV.x * _ambxV.x + _ambxV.y * _ambxV.y); '
    'var _ambxT:int = getTimer(); if(_ambxT >= this._ambxAt + 100) { '
    'var _ambxS:Number = Math.min(1,this._ambxDist / FrameBounds.width * 1000 / Math.max(50,_ambxT - this._ambxAt) / 2); '
    'this._ambxAt = _ambxT; this._ambxDist = 0; if(_ambxS > 0.01) { SC.ambxSend("D " + _ambxS.toFixed(3)); } } }')

# Every hook: class, then where (start = first line of a function, before / after = beside a line
# that is in the class once, members = in the class) and our line. SC = the sender above.
HOOKS = {
    "soundEngine.SoundCoordinator": [
        ("members", SENDER),
        ("start", "public static function activateSet(param1:String) : void", '_ambxBg = -1; ambxSend("S " + param1);'),
        ("start", "public static function fireEvent(param1:String, param2:Number) : Array",
         'ambxSend("E " + param1 + " " + param2);'),
        ("start", "public static function sustainRollingEvent(param1:String, param2:Number, param3:int = 0) : Array",
         'if(param2 > 0.01 && ambxDue("roll " + param1 + param3,100)) { ambxSend("R " + param1 + " " + param2); }'),
    ],
    "alphabet.module.phase.Phase": [
        ("members", "\n      private var _ambxLen:Number;\n"),
        ("start", "public function Phase(param1:String, param2:Number, param3:Function, param4:Function, param5:Function, param6:Boolean)",
         "this._ambxLen = param2;"),
        ("start", "public function begin() : void", 'SC.ambxSend("P " + this._name + " " + this._ambxLen);'),
    ],
    "alphabet.core.AlphabetModule": [
        ("start", "protected function drawBg(param1:int) : void", "SC.ambxBack(param1);"),
    ],
    "util.touch.TouchHandler": [
        ("start", "protected function onTouch(param1:TouchVector) : void", 'SC.ambxObj("G",this._touchSpace);'),
        ("start", "protected function onRelease(param1:TouchVector) : void", 'SC.ambxObj("U",this._touchSpace);'),
    ],
    "util.touch.TouchStage": [
        ("members", TOUCH_MEMBERS),
        ("after", "this.mouseTouch.isMouseTouch = true;",
         'this._ambxDown = true; this._ambxDist = 0; SC.ambxTouch("T",this.mouseTouch.x,this.mouseTouch.y);'),
        ("start", "public function mouseUp(param1:Event = null) : void", 'this._ambxDown = false; SC.ambxSend("L");'),
        ("after", "this.mouseTouch.y = _loc2_.y;", TOUCH_STEP),
    ],

    # A: the birds
    "A.birds.BirdRender": [
        ("before", 'fireSoundWithVol("bird.flap.individual"', "SC.ambxAt(this);"),
        ("after", "this.anchorPoint.locate();", 'if(!param3) { SC.ambxTrack("bird",this,_loc8_ / 12,this); }'),
    ],
    # B: every bug and the butterfly in their own colours
    "B.BugGenerator": [
        ("after", "_loc6_.setPalette(_loc7_);", 'SC.ambxKeep(_loc6_,_loc7_.getColor("wings"));'),
        ("after", "_loc6_.updateRender(param3);", 'SC.ambxTrack("bug",_loc7_,-1,_loc7_);'),
    ],
    "B.bugs.butterfly.LargeButterfly": [
        ("after", "this.form.setPalette(param1);", 'SC.ambxKeep(this.form,param1.getColor("wings"));'),
        ("start", "public function updateRender() : void",
         'SC.ambxTrack("butterfly",null,-1,this.form,this.form.localPoint());'),
    ],
    "B.bugs.butterfly.SoloButterflyForm": [
        ("members", "\n      public function localPoint() : Point\n      {\n         return this._anchorPoint.vPoint();\n      }\n"),
    ],
    # D: the sky, the sun, the clouds
    "D.$_D": [
        ("after", "setObjectColor(this.cloudClip,_loc6_);", "SC.ambxBack(_loc5_);"),
    ],
    "D.sun.Sun": [
        ("after", "setObjectColor(this.form,param1.getColor(\"base\"));", 'SC.ambxKeep(this,param1.getColor("base"));'),
        ("before", 'rollingSound("sun.move"', 'SC.ambxTrack("sun",null,-1,this,this.pos.toPoint());'),
    ],
    "D.dayDream.DayDreamSource": [
        ("before", 'rollingSoundWithChannel("daydream.squish"',
         'SC.ambxTrack("cloud",this,Math.abs(this._squishVel) * 8,null,this._screenTrackingCoords);'),
    ],
    # E: the egg, the elephant, the globe; the tremble is size x speed of the shake: the roar
    # (0.02 x 0.3) is 1, breathing with the mouth open (0.01 x 0.05) about 0.08
    "E.egg.Egg": [
        ("before", 'fireSoundWithVol("egg.bounce"', "SC.ambxAt(this);"),
        ("after", "this.collider.setRote(this.rote);", 'SC.ambxTrack("egg",null,-1,this);'),
    ],
    "E.ElephantHandler": [
        ("after", "this.body.setWalkOffsetX(-this._xDragSpring.getPos());", 'SC.ambxTrack("elephant",null,-1,this.body);'),
    ],
    "E.EarthHandler": [
        ("after", "this._globeAnchor.customLocate(param1);", 'SC.ambxTrack("globe",null,-1,this.form,this._globeAnchor);'),
    ],
    "E.LetterShapeManager": [
        ("after", "this.trembleOsc += this.currPhase.trembleRate;",
         'SC.ambxValue("tremble",this.currPhase.trembleMag * this.currPhase.trembleRate / 0.006);'),
    ],
    # F: how hard the propeller blows
    "F.fan.Fan": [
        ("after", "this.blowStrength += _loc3_;", 'SC.ambxValue("fan",this.blowStrength);'),
    ],
    # G: every flower and ghost in its own colour
    "G.flowers.GardenFlower": [
        ("start", "public function config(param1:int, param2:int, param3:int, param4:int, param5:int, param6:BezierPath, param7:BezierPath, param8:BezierPath) : void",
         "SC.ambxKeep(this,param2);"),
        ("start", "public function initGrow() : void", "SC.ambxCol(this); SC.ambxAt(this,this._rootPoint);"),
        ("before", 'rollingSound("flower.rustle"',
         'SC.ambxTrack("rustle",this,zeroToOne((_loc5_ - this.DRAG_SOUND_THRESH) / this.DRAG_SOUND_RANGE),this,this._rootPoint);'),
        ("before", "fireSound(this._pluckSoundKey);", "SC.ambxCol(this); SC.ambxAt(this,this._rootPoint);"),
    ],
    "G.ghosts.GhostForm": [
        ("after", "this.lightColor = param1;", "SC.ambxKeep(this,param1);"),
    ],
    "G.ghosts.GhostManager": [
        ("after", "_loc1_.updateRender();",
         'SC.ambxTrack("ghost",_loc1_.getForm(),-1,_loc1_.getForm(),"mid");'),
    ],
    # H: which animal
    "H.$_H": [
        ("start", "private function onAnimalAnimate(param1:AnimalHead, param2:Boolean) : void", 'SC.ambxAt(param1,"mid");'),
    ],
    # I: the ball, and how full it is while it fills or empties
    "I.inside.BallTossManager": [
        ("before", "this._rawInflateProg = param1;",
         'if(param1 != this._rawInflateProg) { SC.ambxTrack(param1 > this._rawInflateProg ? "inflate" : "deflate",null,param1,this._ball); }'),
        ("start", "public function step(param1:Number) : void", 'if(param1 > 0.5) { SC.ambxTrack("ball",null,-1,this._ball); }'),
    ],
    # J: the balls in their own colours, the jellyfish
    "J.juggle.JuggleRenderLetter": [
        ("before", "this.dynamicLayer.addPart(_loc6_);",
         'SC.ambxKeep(_loc6_,param2.getPalette(["a","b","c"][this._balls.length % 3]).getColor("base"));'),
    ],
    "J.juggle.JuggleBallThreeDee": [
        ("after", "this._ballForm.customLocate(param1);", 'SC.ambxTrack("jball",this,-1,this._ballForm);'),
    ],
    "J.jellyfish.JellyfishRender": [
        ("after", "this.head.customLocate(param1);", 'SC.ambxTrack("jelly",null,-1,this.head);'),
    ],
    # K: the feather that is held
    "K.knight.plume.KnightFeather": [
        ("after", "this._dragTouch = param1;", 'SC.ambxCol(this._lightColor); SC.ambxSend("E hook.feather 1");'),
        ("before", 'fireSound("knight.feather.withdraw");', "SC.ambxCol(this._lightColor);"),
    ],
    # L: the sleeper's breath, the log
    "L.lazy.FlexibleForm": [
        ("after", "_loc8_ = scurve(_loc7_ * 2);", 'SC.ambxValue("breath",_loc8_);'),
    ],
    "L.log.SingleLogHandler": [
        ("after", "this._log.customRender(param1,param1);", 'SC.ambxTrack("log",null,-1,this._log,this._log.getAnchor());'),
    ],
    # N: which neighbour, how full the nose is, which way the neck leans; the nose pushes the neck
    # every frame while it fills or empties (0.002 = full)
    "N.neighbors.NeighborSlot": [
        ("after", "this._bodyColor = param3;", "SC.ambxKeep(this,param3);"),
    ],
    "N.neighbors.NeighborFigure": [
        ("after", "this.body.setColor(param3);", "SC.ambxKeep(this,param3);"),
        ("before", 'fireSound("neighbor.touch");', "SC.ambxCol(this); SC.ambxAt(this.headShell);"),
        ("before", 'fireSound("neighbor.release");', "SC.ambxCol(this); SC.ambxAt(this.headShell);"),
    ],
    "N.NeighborsHandler": [
        ("after", "this.configManager.checkOut(param1);", "SC.ambxCol(param1); SC.ambxAt(param1);"),
    ],
    "N.NoseHandler": [
        ("after", "this._inflateCounter.stepToTarget(this._isInflating ? 1 : 0);",
         'if(this._isInflating ? this._inflateCounter.getProg() < 0.97 : this._inflateCounter.getProg() > 0.05) '
         '{ SC.ambxTrack(this._isInflating ? "inflate" : "deflate",null,this._inflateCounter.getProg(),this._form,"mid"); }'),
    ],
    "N.NeckHandler": [
        ("after", "this._spine.setNodeAngleVel(2,param1);", 'SC.ambxValue("jolt",Math.abs(param1) / 0.002);'),
        ("before", 'rollingSoundWithThresholdAndChannel("neck.creak"',
         'SC.ambxTrack("neck",null,zeroToOne(abs(_loc7_) * this.MOTION_SOUND_FACTOR),this.bowtie);'),
    ],
    # O: the orange, the planets in their own colours
    "O.OrangeRollHandler": [
        ("after", "this._orangeShadow.aX = _loc4_.x;", 'SC.ambxTrack("orange",null,-1,this._orange);'),
    ],
    "O.OrbitHandler": [
        ("after", "param3.setPalette(param2,SPECK_ALPHA);", 'SC.ambxKeep(param3,param2.getColor("base"));'),
    ],
    "O.orbit.Orbiter": [
        ("after", "this._model.setDrag(true);",
         'SC.ambxCol(this._form); SC.ambxAt(this._form); SC.ambxSend("E hook.planet.grab 1");'),
        ("after", "this._form.setSpin(this._model.getSpin());", 'SC.ambxTrack("planet",this._form,-1,this._form);'),
    ],
    "O.OstrichHandler": [
        ("before", 'fireSoundWithVol("ostrich.step"', 'SC.ambxAt(this._ostrichRender,"mid");'),
    ],
    # P: the pinwheel's turn per frame (the game's own sound uses x10 too); who plays what where
    "P.PinWheelHandler": [
        ("after", "this._spin += this._spinVel;", 'SC.ambxValue("pinwheel",Math.abs(this._spinVel) * 10);'),
    ],
    "P.parade.decorations.ParadeCymbals": [
        ("before", 'fireSoundWithVol("parade.cymbals",1);', 'SC.ambxAt(_container,"mid");'),
    ],
    "P.parade.decorations.ParadeDrum": [
        ("before", 'fireSoundWithVol("parade.drum",1);', 'SC.ambxAt(_container,"mid");'),
    ],
    "P.parade.decorations.ParadeHorn": [
        ("before", "this._blowSound = fireSound(", 'SC.ambxAt(_container,"mid");'),
    ],
    # Q: how hard the letter shakes (about 0..4 a frame), each duck, each patch
    "Q.$_Q": [
        ("after", "this.rumblePos = addPoints(this.rumblePos,this.rumbleVel);",
         'SC.ambxValue("quake",Math.sqrt(this.rumbleVel.x * this.rumbleVel.x + this.rumbleVel.y * this.rumbleVel.y) / 3);'),
    ],
    "Q.ducks.Duck": [
        ("before", 'fireSoundWithVol("duck.footstep"', "SC.ambxCol(this._baseColor); SC.ambxAt(this);"),
        ("before", 'fireSound("duck.quack");', "SC.ambxCol(this._baseColor); SC.ambxAt(this);"),
    ],
    "Q.quilt.RenderPatch": [
        ("after", "this._endBgColor = param8;", "SC.ambxKeep(this,param8);"),
    ],
    "Q.quilt.QuiltPatch": [
        ("before", 'fireSound("quilt.pickup");', 'SC.ambxCol(this._renderPatch); SC.ambxAt(this._renderPatch,"mid");'),
        ("before", 'fireSound("quilt.snap");', 'SC.ambxCol(this._renderPatch); SC.ambxAt(this._renderPatch,"mid");'),
        ("before", 'fireSoundWithVol("quilt.bounce"', 'SC.ambxCol(this._renderPatch); SC.ambxAt(this._renderPatch,"mid");'),
    ],
    # R: every drop, and which foot of the robot
    "R.RainHandler": [
        ("before", 'fireSoundWithVol("rain.hit.robot"', "SC.ambxAt(param1);"),
        ("before", 'fireSoundWithVol("rain.hit.ground"', "SC.ambxAt(param1);"),
    ],
    "R.robot.RobotModel": [
        ("before", 'rollingSoundWithChannel("robot.leg.compress"',
         'SC.ambxTrack("leg." + param3,null,zeroToOne(_loc7_),null,SC.ambxFrame(_loc4_.x,0.95));'),
        ("before", 'fireSoundWithVol("robot.step"', "SC.ambxAt(null,SC.ambxFrame(_loc4_.x,0.95));"),
    ],
    # S: which sock, every snake
    "S.sock.SockHandler": [
        ("before", 'fireSound("sock.intro");', 'SC.ambxAt(_loc2_,"mid");'),
    ],
    "S.snake.SnakeRender": [
        ("after", "this._eyeAnchor.customLocate(param3);", 'SC.ambxTrack("snake",this,-1,this,this._eyeAnchor);'),
    ],
    # T: where each toy grows; the tambourine's shake is 1 at the hit and dies away in 1.5 s
    "T.TreeDangler": [
        ("before", "fireSound(this._introEventName);", 'SC.ambxAt(this.container,"mid");'),
    ],
    "T.danglers.TambourineDangler": [
        ("after", "_loc6_ = easeIn(1 - this._vibrateCounter.getProg());", 'SC.ambxValue("tambourine",_loc6_);'),
    ],
    # U: where a tear lands
    "U.TearDrop": [
        ("before", 'fireSoundWithVol("upset.teardrop.splash"', "SC.ambxAt(this);"),
    ],
    # V: the vacuum's mouth, and what it swallows
    "V.VacuumHandler": [
        ("before", 'rollingSound("vacuum.suck.bg",1);', 'SC.ambxTrack("spout",null,-1,this._spout);'),
    ],
    "V.village.VillageObject": [
        ("before", "fireSound(this._appearEventName);", "SC.ambxCol(this); SC.ambxAt(this);"),
        ("before", "fireSound(this._swallowEventName);", "SC.ambxCol(this); SC.ambxAt(this);"),
    ],
    "V.village.VillageBuildingBox": [
        ("after", 'this.box.setSideColor(1,_palette.getColor("light"));', 'SC.ambxKeep(this,_palette.getColor("light"));'),
    ],
    "V.village.VillageBuildingQuadSleeve": [
        ("after", "_loc12_ = _loc2_.getColor(_loc10_);", "SC.ambxKeep(this,_loc12_);"),
    ],
    # W: the wagon, and which wheel lands
    "W.WagonHandler": [
        ("after", "this.wheelAnchor.customLocate(param1);",
         'SC.ambxTrack("wagon",null,-1,this.wheelShadowLayer,this.wheelAnchor);'),
        ("before", 'fireSoundWithVol("wagon.wheel.collide"',
         "SC.ambxAt(null,SC.ambxFrame(this.getWheelPos(_loc8_ && !this.lastWheelHit0 ? 0 : 1).x + this.aX,0.9));"),
    ],
    # X: the lens; every bar in its own colour, low notes left
    "X.xray.XRayLens": [
        ("after", "this.maskPoint.customLocate(param1);", 'SC.ambxTrack("lens",null,-1,this,this.maskPoint);'),
    ],
    "X.model.XModel": [
        ("before", 'fireSound(joinStrings("xylophone.hit."',
         "SC.ambxCol(this.barModels[_loc5_].getLightColor()); SC.ambxAt(null,SC.ambxFrame(FrameBounds.width * (0.45 - 0.9 * _loc5_ / 12),0.5));"),
    ],
    # Y: the yo-yo
    "Y.YoYoHandler": [
        ("after", "this._render.customRender(param1);", 'SC.ambxTrack("yoyo",null,-1,this._render,"mid");'),
    ],
    # Z: every zipper in its own colour, the flying kids
    "Z.zipper.ZeeUnitWithZipper": [
        ("after", "this._model.configTouch(this,this._tabAndSlider.getHitForm(),_touchTranslator);",
         'SC.ambxKeep(this._model,param8.getColor("light")); SC.ambxKeep(this,param8.getColor("light"));'),
        ("before", 'fireSound("zipper.appear");', 'SC.ambxCol(this); SC.ambxAt(this,"mid");'),
    ],
    "Z.zipper.model.ZeeModelWithZipper": [
        ("before", 'fireSoundWithVol("zipper.tug.tick",_loc4_);', "SC.ambxCol(this);"),
    ],
    "Z.zoom.kidSwarm.SwooperModel": [
        ("before", 'rollingSoundWithThresholdAndChannel("zoom.kid.swoop"', 'SC.ambxTrack("kid",this,-1,this._render);'),
    ],
}

IMPORTS = ["soundEngine.SoundCoordinator", "alphabet.core.FrameBounds", "flash.net.Socket", "flash.events.Event",
           "flash.events.IOErrorEvent", "flash.events.SecurityErrorEvent", "flash.utils.getTimer",
           "flash.utils.getQualifiedClassName", "flash.utils.Dictionary", "flash.display.DisplayObject", "flash.geom.Point",
           "flash.geom.Rectangle"]


def find_once(src, anchor):
    if src.count(anchor) != 1:
        raise SystemExit("could not find: " + anchor + " (different game version?)")
    return src.index(anchor)


def add_hooks(cls, src):
    """The class's source with its hooks in it."""
    package, name = cls.rsplit(".", 1)
    ours = ""
    for how, *what in HOOKS[cls]:
        code = " " + re.sub(r"\bSC\.", "soundEngine.SoundCoordinator.", what[-1]) + " "
        ours += code
        if how == "members":
            m = re.search(r"public class " + re.escape(name) + r"\b[^\n]*\n\s*\{\n", src)
            at = m.end() if m else find_once(src, "class " + name)
        elif how == "start":
            at = src.index("{\n", find_once(src, what[0])) + 2
        else:
            at = find_once(src, what[0]) + (len(what[0]) if how == "after" else 0)
        src = src[:at] + code + src[at:]
    needed = [i for i in IMPORTS if i != cls and re.search(r"\b" + i.rsplit(".", 1)[1] + r"\b", ours)
              and "import " + i + ";" not in src]
    head = re.search(r"package " + re.escape(package) + r"\s*\n\{\n", src)
    if not head:
        raise SystemExit("could not find package " + package)
    return src[: head.end()] + MARK + "\n" + "".join("   import " + i + ";\n" for i in needed) + src[head.end():]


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


def check_closed(game):
    """Stop before anything is changed when the running game holds the mod's DLL."""
    dll = os.path.join(game, "dinput8.dll")
    try:
        if os.path.exists(dll):
            open(dll, "r+b").close()
    except OSError:
        raise SystemExit("close Metamorphabet first, then run this again (nothing was changed)")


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

    check_closed(game)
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
        run(["java", "-jar", a.ffdec, "-selectclass", ",".join(HOOKS), "-export", "script", tmp, orig])
        replace = []
        for cls in HOOKS:
            path = os.path.join(tmp, "scripts", *cls.split(".")) + ".as"
            src = open(path, encoding="utf-8").read()
            if MARK in src:
                raise SystemExit("backup is already patched; restore the original first")
            open(path, "w", encoding="utf-8").write(add_hooks(cls, src))
            replace += [cls, path]
        out = os.path.join(tmp, "_content.swf")
        run(["java", "-jar", a.ffdec, "-replace", orig, out] + replace)
        shutil.copy2(out, swf)
    print("patched", swf, "(original kept as _content.swf.orig; --restore puts it back)")
    install_mod(game, a.shim)
    return 0


if __name__ == "__main__":
    sys.exit(main())
