package
{
	import f4mp.ui.Brackets;
	import f4mp.ui.Style;

	import flash.display.MovieClip;
	import flash.display.Shape;
	import flash.display.Sprite;
	import flash.text.TextField;

	// The movie of a conversation had together (src/game/UiTalkChoices.cpp loads it as Interface/F4Multiplayer/TalkChoices.swf):
	// a panel at the right of the screen with a friend's choices, each with the arrow key that suggests it and the names of
	// those who do. It takes no input. The plugin sets everything through SetState, from inside the menu's own update.
	public class TalkChoices extends MovieClip
	{
		private static const WIDTH:Number = 330;
		private static const RIGHT:Number = 1232;  // on the game's 1280x720 stage
		private static const BOTTOM:Number = 335;  // above the crosshair's name and keys, which a friend in the way fills
		private static const INSET:Number = 14;
		private static const ARROW_ROOM:Number = 26;
		private static const TITLE_SIZE:Number = 18;
		private static const TEXT_SIZE:Number = 17;
		private static const SMALL_SIZE:Number = 13;
		private static const ROW_GAP:Number = 5;
		private static const TICK:Number = 9;
		private static const FIRST:int = 3;   // where the choices begin in SetState's list
		private static const FIELDS:int = 3;  // of each choice there
		// The choices as the game numbers them (positive, negative, neutral, question) from the top key down, and each one's
		// arrow, turned from pointing right.
		private static const ORDER:Array = [ 3, 2, 1, 0 ];
		private static const TURN:Array = [ 90, 0, 180, -90 ];

		private var panel:Sprite = new Sprite();

		public function TalkChoices()
		{
			super();
			mouseEnabled = false;
			mouseChildren = false;
			addChild(panel);
		}

		public function SetState(a_values:Array):void
		{
			Style.Clear(panel);
			var title:String = String(a_values[0]);
			if (title == "") {
				return;
			}
			var hint:String = String(a_values[1]);
			var color:uint = uint(a_values[2]);
			var content:Sprite = new Sprite();
			var y:Number = INSET - 4;
			y = Add(content, title, TITLE_SIZE, color, INSET, y, WIDTH - INSET * 2, Style.BOLD_FONT) + ROW_GAP;
			for each (var choice:int in ORDER) {
				var at:int = FIRST + choice * FIELDS;
				var text:String = String(a_values[at]);
				if (text != "") {
					y = Row(content, text, String(a_values[at + 1]), Boolean(a_values[at + 2]), TURN[choice], color, y) + ROW_GAP;
				}
			}
			if (hint != "") {
				y = Add(content, hint, SMALL_SIZE, color, INSET, y, WIDTH - INSET * 2, Style.FONT);
			}
			var height:Number = Math.round(y + INSET - 4);
			var back:Shape = new Shape();
			back.graphics.beginFill(Style.BLACK, 0.55);
			back.graphics.drawRect(0, 0, WIDTH, height);
			back.graphics.endFill();
			panel.addChild(back);
			panel.addChild(content);
			panel.addChild(Brackets.Panel(WIDTH, height, TICK, color, 1));
			panel.x = RIGHT - WIDTH;
			panel.y = Math.max(20, BOTTOM - height);
		}

		// One choice: ours filled as the game fills the row chosen in a list. Returns where it ends.
		private function Row(a_to:Sprite, a_text:String, a_names:String, a_mine:Boolean, a_turn:Number, a_color:uint, a_top:Number):Number
		{
			var fill:Shape = new Shape();
			a_to.addChild(fill);
			var ink:uint = a_mine ? Style.BLACK : a_color;
			var left:Number = INSET + ARROW_ROOM;
			var bottom:Number = Add(a_to, a_text, TEXT_SIZE, ink, left, a_top, WIDTH - INSET - left, Style.FONT);
			var arrow:Shape = new Shape();
			arrow.graphics.beginFill(ink);
			arrow.graphics.moveTo(6, 0);
			arrow.graphics.lineTo(-5, -7);
			arrow.graphics.lineTo(-5, 7);
			arrow.graphics.lineTo(6, 0);
			arrow.graphics.endFill();
			arrow.rotation = a_turn;
			arrow.x = INSET + 9;
			arrow.y = a_top + 13;
			a_to.addChild(arrow);
			if (a_names != "") {
				bottom = Add(a_to, a_names, SMALL_SIZE, ink, left, bottom - 4, WIDTH - INSET - left, Style.BOLD_FONT);
			}
			if (a_mine) {
				fill.graphics.beginFill(a_color);
				fill.graphics.drawRect(INSET - 4, a_top, WIDTH - (INSET - 4) * 2, bottom - a_top);
				fill.graphics.endFill();
			}
			return bottom;
		}

		private function Add(a_to:Sprite, a_text:String, a_size:Number, a_color:uint, a_x:Number, a_y:Number, a_width:Number, a_font:String):Number
		{
			var field:TextField = Style.Text("", a_size, a_color, 1, a_font);
			field.multiline = true;
			field.wordWrap = true;
			field.width = a_width;
			field.text = a_text;
			field.x = a_x;
			field.y = a_y;
			a_to.addChild(field);
			return a_y + field.height;
		}
	}
}
