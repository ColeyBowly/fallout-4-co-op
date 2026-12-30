package
{
	import f4mp.ui.Marker;
	import f4mp.ui.Style;

	import flash.display.MovieClip;
	import flash.display.Shape;
	import flash.display.Sprite;
	import flash.text.TextField;

	// The push-to-talk HUD's movie (src/game/UiTalkHud.cpp loads it as Interface/F4Multiplayer/TalkHud.swf): a microphone with two
	// brackets each side, between the crit meter and the fatigue head, shown while the player transmits. The brackets light
	// with the mic's level. At the left edge, clear of the game's own HUD, the friends who are talking: each one's compass mark and
	// name, with a radio's waves behind it when they are heard over that. It takes no input. The plugin sets everything through
	// SetState and SetSpeakers, from inside the menu's own update.
	public class TalkHud extends MovieClip
	{
		private static const CENTER_X:Number = 907;  // on the game's 1280x720 stage
		private static const POWER_ARMOR_X:Number = 871;  // in power armor, whose HUD has its meters elsewhere (980 at 1440 wide)
		private static const CENTER_Y:Number = 658;
		private static const SCALE:Number = 0.75;
		private static const STROKE:Number = 4;
		private static const SHADOW:Number = 2;  // the shadow's offset, down and right, as the game's hard shadow

		private static const FIELDS:int = 4;  // of each friend in SetSpeakers' list
		private static const SPEAKERS_X:Number = 64;
		private static const SPEAKERS_Y:Number = 400;  // the lowest name; the others go up from it
		private static const SPEAKER_GAP:Number = 26;
		private static const SPEAKERS_MOST:int = 7;
		private static const NAME_SIZE:Number = 18;

		private var speakers:Sprite = new Sprite();
		private var icon:Sprite = new Sprite();
		private var mic:Shape = new Shape();
		private var inner:Shape = new Shape();
		private var outer:Shape = new Shape();
		// The same symbol in black under it: its shadow, as bright as what it's under.
		private var micShadow:Shape = new Shape();
		private var innerShadow:Shape = new Shape();
		private var outerShadow:Shape = new Shape();
		private var color:int = -1;

		public function TalkHud()
		{
			super();
			mouseEnabled = false;
			mouseChildren = false;
			icon.x = CENTER_X;
			icon.y = CENTER_Y;
			icon.scaleX = SCALE;
			icon.scaleY = SCALE;
			for each (var shadow:Shape in [ outerShadow, innerShadow, micShadow ]) {
				shadow.x = SHADOW;
				shadow.y = SHADOW;
				icon.addChild(shadow);
			}
			icon.addChild(outer);
			icon.addChild(inner);
			icon.addChild(mic);
			icon.visible = false;
			addChild(icon);
			addChild(speakers);
		}

		// The friends talking now, FIELDS values each: their mark's shape and color, their name, and whether it is over the radio.
		public function SetSpeakers(a_values:Array):void
		{
			while (speakers.numChildren > 0) {
				speakers.removeChildAt(0);
			}
			var count:int = Math.min(a_values.length / FIELDS, SPEAKERS_MOST);
			for (var i:int = 0; i < count; ++i) {
				var row:Sprite = Row(int(a_values[i * FIELDS]), uint(a_values[i * FIELDS + 1]), String(a_values[i * FIELDS + 2]), Boolean(a_values[i * FIELDS + 3]));
				row.x = SPEAKERS_X;
				row.y = SPEAKERS_Y - (count - 1 - i) * SPEAKER_GAP;
				speakers.addChild(row);
			}
		}

		private function Row(a_shape:int, a_color:uint, a_name:String, a_radio:Boolean):Sprite
		{
			var row:Sprite = new Sprite();
			for each (var shadow:Boolean in [ true, false ]) {
				var offset:Number = shadow ? 1 : 0;
				var mark:Shape = Marker.Draw(shadow ? Style.BLACK : a_color, a_shape, 1);
				mark.x = offset;
				mark.y = offset;
				row.addChild(mark);
				var name:TextField = Style.Text(a_name, NAME_SIZE, shadow ? Style.BLACK : a_color, 1, Style.BOLD_FONT);
				name.x = 14 + offset;
				name.y = -name.height / 2 + offset;
				row.addChild(name);
				if (a_radio) {
					var waves:Shape = new Shape();
					waves.graphics.lineStyle(2, shadow ? Style.BLACK : a_color, 1, false, "normal", "round");
					for each (var size:Number in [ 4, 7, 10 ]) {
						waves.graphics.moveTo(size, -size);
						waves.graphics.curveTo(size * 1.8, 0, size, size);
					}
					waves.x = name.x + name.width + 2;
					waves.y = offset;
					row.addChild(waves);
				}
			}
			return row;
		}

		public function SetState(a_on:Boolean, a_inner:Number, a_outer:Number, a_color:uint, a_powerArmor:Boolean = false):void
		{
			icon.x = a_powerArmor ? POWER_ARMOR_X : CENTER_X;
			if (color != int(a_color)) {
				color = int(a_color);
				Draw(mic, inner, outer, a_color);
				Draw(micShadow, innerShadow, outerShadow, 0x000000);
			}
			icon.visible = a_on;
			inner.alpha = a_inner;
			outer.alpha = a_outer;
			innerShadow.alpha = a_inner;
			outerShadow.alpha = a_outer;
		}

		private function Draw(a_mic:Shape, a_inner:Shape, a_outer:Shape, a_color:uint):void
		{
			a_mic.graphics.clear();
			a_mic.graphics.beginFill(a_color);
			a_mic.graphics.drawRoundRect(-6.5, -22, 13, 27, 13, 13);
			a_mic.graphics.endFill();
			a_mic.graphics.lineStyle(STROKE, a_color, 1, false, "normal", "round");
			a_mic.graphics.moveTo(-14, -3);
			a_mic.graphics.lineTo(-14, 1);
			a_mic.graphics.curveTo(-14, 15, 0, 15);
			a_mic.graphics.curveTo(14, 15, 14, 1);
			a_mic.graphics.lineTo(14, -3);
			a_mic.graphics.moveTo(0, 15);
			a_mic.graphics.lineTo(0, 24);
			a_mic.graphics.moveTo(-8, 25);
			a_mic.graphics.lineTo(8, 25);
			Bracket(a_inner, a_color, 21, 27, 12);
			Bracket(a_outer, a_color, 30, 39, 19);
		}

		// One bracket each side, bowing out from a_near at its ends to a_far at its middle.
		private function Bracket(a_shape:Shape, a_color:uint, a_near:Number, a_far:Number, a_half:Number):void
		{
			a_shape.graphics.clear();
			a_shape.graphics.lineStyle(STROKE, a_color, 1, false, "normal", "round");
			for each (var side:Number in [ -1, 1 ]) {
				a_shape.graphics.moveTo(side * a_near, -a_half);
				a_shape.graphics.curveTo(side * a_far, 0, side * a_near, a_half);
			}
		}
	}
}
