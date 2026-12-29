package
{
	import f4mp.ui.Style;

	import flash.display.Graphics;
	import flash.display.MovieClip;
	import flash.display.Shape;
	import flash.display.Sprite;
	import flash.text.TextField;

	// The movie of the pings' marks in the world (src/game/UiPingHud.cpp loads it as Interface/F4Multiplayer/PingHud.swf): for
	// each an icon by what it means, with how far it is under it in the pinger's color, and a pointer when it waits at the
	// screen's edge. It takes no input. The plugin sets everything through SetMarks, from inside the menu's own update.
	public class PingHud extends MovieClip
	{
		// What a ping reads as (PingGestures::Reading).
		private static const LOOK:int = 0;
		private static const LOOT:int = 1;
		private static const ENEMY:int = 2;
		private static const GOING:int = 3;

		private static const DARK:uint = 0x101010;
		private static const OUTLINE:Number = 6;  // the dark line under the colored one, so a mark stands out on anything
		private static const LINE:Number = 3;
		private static const TEXT_SIZE:Number = 15;
		private static const TEXT_Y:Number = 15;  // under the icon
		private static const POINTER:Number = 24;  // from the icon's middle to the pointer
		private static const FIELDS:int = 7;  // of each mark in SetMarks' list

		private var marks:Vector.<Sprite> = new Vector.<Sprite>();

		public function PingHud()
		{
			super();
			mouseEnabled = false;
			mouseChildren = false;
		}

		// The marks there are, FIELDS values each: reading, color, x, y, whether it is at the edge, the way there from the
		// middle (degrees), the text under it.
		public function SetMarks(a_values:Array):void
		{
			var count:int = a_values.length / FIELDS;
			while (marks.length < count) {
				var made:Sprite = NewMark();
				marks.push(made);
				addChild(made);
			}
			for (var i:int = 0; i < marks.length; ++i) {
				var mark:Sprite = marks[i];
				mark.visible = i < count;
				if (i < count) {
					Set(mark, a_values, i * FIELDS);
				}
			}
		}

		private function NewMark():Sprite
		{
			var mark:Sprite = new Sprite();
			var icon:Shape = new Shape();
			icon.name = "icon";
			mark.addChild(icon);
			var pointer:Shape = new Shape();
			pointer.name = "pointer";
			mark.addChild(pointer);
			for each (var name:String in [ "shadow", "text" ]) {
				var text:TextField = Style.Text("", TEXT_SIZE, Style.WHITE, 1, Style.BOLD_FONT);
				text.name = name;
				mark.addChild(text);
			}
			mark.name = "";
			return mark;
		}

		private function Set(a_mark:Sprite, a_values:Array, a_at:int):void
		{
			var reading:int = int(a_values[a_at]);
			var color:uint = uint(a_values[a_at + 1]);
			var icon:Shape = a_mark.getChildByName("icon") as Shape;
			var pointer:Shape = a_mark.getChildByName("pointer") as Shape;
			if (a_mark.name != "r" + reading) {  // drawn afresh only when it looks different
				a_mark.name = "r" + reading;
				icon.graphics.clear();
				DrawIcon(icon.graphics, reading, DARK, OUTLINE);
				DrawIcon(icon.graphics, reading, ColorOf(reading), LINE);
				DrawPointer(pointer.graphics, ColorOf(reading));
			}
			a_mark.x = Number(a_values[a_at + 2]);
			a_mark.y = Number(a_values[a_at + 3]);
			pointer.visible = Boolean(a_values[a_at + 4]);
			pointer.rotation = Number(a_values[a_at + 5]);
			SetText(a_mark.getChildByName("shadow") as TextField, String(a_values[a_at + 6]), DARK, 1);
			SetText(a_mark.getChildByName("text") as TextField, String(a_values[a_at + 6]), color, 0);
		}

		private function SetText(a_field:TextField, a_text:String, a_color:uint, a_offset:Number):void
		{
			a_field.textColor = a_color;
			if (a_field.text != a_text) {
				a_field.text = a_text;
				a_field.x = -a_field.width / 2 + a_offset;
				a_field.y = TEXT_Y + a_offset;
			}
		}

		// The same meanings, shapes and colors as SkyrimCoop's.
		private function ColorOf(a_reading:int):uint
		{
			switch (a_reading) {
			case ENEMY:
				return 0xE8402F;
			case GOING:
				return 0x4FD05A;
			case LOOT:
				return 0xF2C230;
			default:
				return 0xF2F2F2;
			}
		}

		// Each about 24 across, its middle at (0, 0).
		private function DrawIcon(a_graphics:Graphics, a_reading:int, a_color:uint, a_line:Number):void
		{
			a_graphics.lineStyle(a_line, a_color, 1, false, "normal", "round", "round");
			switch (a_reading) {
			case ENEMY:  // a cross
				a_graphics.moveTo(-10, -10);
				a_graphics.lineTo(10, 10);
				a_graphics.moveTo(10, -10);
				a_graphics.lineTo(-10, 10);
				break;
			case GOING:  // two chevrons, down to the spot
				for each (var top:Number in [ -10, 0 ]) {
					a_graphics.moveTo(-10, top);
					a_graphics.lineTo(0, top + 9);
					a_graphics.lineTo(10, top);
				}
				break;
			default:  // an arrow down to the spot
				a_graphics.beginFill(a_color);
				a_graphics.moveTo(-4, -12);
				a_graphics.lineTo(4, -12);
				a_graphics.lineTo(4, 0);
				a_graphics.lineTo(10, 0);
				a_graphics.lineTo(0, 11);
				a_graphics.lineTo(-10, 0);
				a_graphics.lineTo(-4, 0);
				a_graphics.lineTo(-4, -12);
				a_graphics.endFill();
				break;
			}
		}

		// To the right of the icon; turned with its shape to the way there.
		private function DrawPointer(a_graphics:Graphics, a_color:uint):void
		{
			a_graphics.clear();
			a_graphics.lineStyle(1.5, DARK, 1);
			a_graphics.beginFill(a_color);
			a_graphics.moveTo(POINTER + 9, 0);
			a_graphics.lineTo(POINTER, -7);
			a_graphics.lineTo(POINTER, 7);
			a_graphics.lineTo(POINTER + 9, 0);
			a_graphics.endFill();
		}
	}
}
