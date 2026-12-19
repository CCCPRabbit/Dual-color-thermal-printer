// ImageConv.cs - converts bitmaps / text into the printer's two bit planes (black + colour)
using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Drawing.Text;

namespace ThermalPrinterGui
{
    // The colours a thermal paper develops. Colour 1 is the "black" plane of the printer (high
    // energy), colour 2 the "colour" plane (low energy). The printer itself knows nothing about
    // the colours; they are used for the preview, the test pattern, the text renderer and to
    // decide which pixels of a picture go to the second plane.
    public class PaperType
    {
        public string Title;                    // shown in the paper list
        public string Name1, Name2;             // colour names for labels
        public string En1, En2;                 // colour names for the test pattern
        public System.Drawing.Color Color1, Color2;
        public bool HasSecond;                  // false: single colour paper
        public bool Custom;                     // colours are chosen by the user

        public PaperType(string title, string name1, string en1, System.Drawing.Color c1,
                         string name2, string en2, System.Drawing.Color c2, bool hasSecond)
        {
            Title = title; Name1 = name1; En1 = en1; Color1 = c1;
            Name2 = name2; En2 = en2; Color2 = c2; HasSecond = hasSecond;
        }

        public static readonly System.Drawing.Color Black = System.Drawing.Color.FromArgb(0, 0, 0);
        public static readonly System.Drawing.Color Orange = System.Drawing.Color.FromArgb(255, 128, 0);
        public static readonly System.Drawing.Color Red = System.Drawing.Color.FromArgb(230, 20, 30);
        public static readonly System.Drawing.Color Blue = System.Drawing.Color.FromArgb(20, 70, 220);
        public static readonly System.Drawing.Color Green = System.Drawing.Color.FromArgb(0, 150, 60);

        // The paper this printer was tuned for; also what the parameterless helpers use.
        public static PaperType Default
        {
            get { return new PaperType("검정 + 오렌지", "검정", "BLACK", Black, "오렌지", "ORANGE", Orange, true); }
        }

        public static PaperType[] Presets()
        {
            PaperType custom = new PaperType("사용자 지정", "1색", "COLOR 1", Black, "2색", "COLOR 2", Orange, true);
            custom.Custom = true;
            return new PaperType[]
            {
                Default,
                new PaperType("검정 + 빨강", "검정", "BLACK", Black, "빨강", "RED", Red, true),
                new PaperType("검정 + 파랑", "검정", "BLACK", Black, "파랑", "BLUE", Blue, true),
                new PaperType("검정 + 초록", "검정", "BLACK", Black, "초록", "GREEN", Green, true),
                new PaperType("검정 단색", "검정", "BLACK", Black, "2색", "", Black, false),
                new PaperType("파랑 단색", "파랑", "BLUE", Blue, "2색", "", Blue, false),
                custom
            };
        }

        // Hue of an RGB colour in degrees (0 = red, 120 = green, 240 = blue).
        public static float Hue(float r, float g, float b)
        {
            float max = Math.Max(r, Math.Max(g, b)), min = Math.Min(r, Math.Min(g, b));
            float d = max - min, h;
            if (d <= 0f) return 0f;
            if (max == r) h = 60f * (((g - b) / d) % 6f);
            else if (max == g) h = 60f * ((b - r) / d + 2f);
            else h = 60f * ((r - g) / d + 4f);
            return (h < 0f) ? h + 360f : h;
        }

        // Does this pixel of a picture belong to the second colour of the paper?
        public bool IsSecond(float r, float g, float b)
        {
            if (!HasSecond) return false;
            float h2 = Hue(Color2.R, Color2.G, Color2.B);
            if (h2 <= 60f || h2 >= 330f)
            {
                // red / orange papers: every clearly reddish pixel
                return (r - Math.Max(g, b) >= 60f) && (r >= 100f);
            }
            float max = Math.Max(r, Math.Max(g, b)), min = Math.Min(r, Math.Min(g, b));
            if (max - min < 60f || max < 100f) return false;      // grey or dark: not a colour
            float dh = Math.Abs(Hue(r, g, b) - h2);
            if (dh > 180f) dh = 360f - dh;
            return dh <= 45f;
        }
    }

    // A print job image: Height dot lines of 384 dots, two planes.
    // Bit 7 of byte 0 of each line is dot #1 (first bit shifted into the head).
    public class PrintImage
    {
        public readonly int Height;
        public readonly byte[] Black;
        public readonly byte[] Color;

        public PrintImage(int height)
        {
            Height = height;
            Black = new byte[height * Proto.HeadBytes];
            Color = new byte[height * Proto.HeadBytes];
        }

        public void Set(byte[] plane, int x, int y)
        {
            plane[y * Proto.HeadBytes + (x >> 3)] |= (byte)(0x80 >> (x & 7));
        }

        public bool Get(byte[] plane, int x, int y)
        {
            return (plane[y * Proto.HeadBytes + (x >> 3)] & (0x80 >> (x & 7))) != 0;
        }

        public int CountDots(byte[] plane)
        {
            int n = 0;
            foreach (byte b in plane)
            {
                for (int v = b; v != 0; v &= v - 1) n++;
            }
            return n;
        }

        // What the paper should look like.
        public Bitmap ToPreview(System.Drawing.Color firstColor, System.Drawing.Color secondColor)
        {
            Bitmap bmp = new Bitmap(Proto.HeadDots, Math.Max(1, Height), PixelFormat.Format24bppRgb);
            BitmapData d = bmp.LockBits(new Rectangle(0, 0, bmp.Width, bmp.Height), ImageLockMode.WriteOnly, PixelFormat.Format24bppRgb);
            byte[] row = new byte[d.Stride];
            for (int y = 0; y < bmp.Height; y++)
            {
                for (int x = 0; x < Proto.HeadDots; x++)
                {
                    byte r = 255, g = 255, b = 255;
                    if (y < Height)
                    {
                        if (Get(Black, x, y)) { r = firstColor.R; g = firstColor.G; b = firstColor.B; }
                        else if (Get(Color, x, y)) { r = secondColor.R; g = secondColor.G; b = secondColor.B; }
                    }
                    row[x * 3] = b; row[x * 3 + 1] = g; row[x * 3 + 2] = r;
                }
                System.Runtime.InteropServices.Marshal.Copy(row, 0, new IntPtr(d.Scan0.ToInt64() + (long)y * d.Stride), d.Stride);
            }
            bmp.UnlockBits(d);
            return bmp;
        }
    }

    public class ConvertOptions
    {
        public int Threshold = 128;        // luminance below this prints in the first colour
        public bool UseColor = true;       // detect pixels of the second colour (two colour papers only)
        public bool Dither = false;        // Floyd-Steinberg error diffusion
        public bool MirrorX = false;       // flip left/right
        public bool Rotate180 = false;
        public PaperType Paper = PaperType.Default;
    }

    public static class ImageConv
    {
        // Scales 'src' to the full head width (keeping the aspect ratio) and converts it.
        public static PrintImage FromBitmap(Bitmap src, ConvertOptions o)
        {
            int w = Proto.HeadDots;
            int h = Math.Max(1, (int)Math.Round((double)src.Height * w / src.Width));
            using (Bitmap scaled = new Bitmap(w, h, PixelFormat.Format24bppRgb))
            {
                using (Graphics g = Graphics.FromImage(scaled))
                {
                    g.Clear(System.Drawing.Color.White);
                    g.InterpolationMode = (src.Width == w) ? InterpolationMode.NearestNeighbor : InterpolationMode.HighQualityBicubic;
                    g.PixelOffsetMode = PixelOffsetMode.Half;
                    g.DrawImage(src, new Rectangle(0, 0, w, h), 0, 0, src.Width, src.Height, GraphicsUnit.Pixel);
                }
                return Convert(scaled, o);
            }
        }

        // 'bmp' must already be 384 pixels wide, 24 bpp.
        public static PrintImage Convert(Bitmap bmp, ConvertOptions o)
        {
            int w = Proto.HeadDots;
            int h = bmp.Height;
            float[] r = new float[w * h], g = new float[w * h], b = new float[w * h];
            PaperType paper = o.Paper ?? PaperType.Default;
            bool useColor = o.UseColor && paper.HasSecond;
            System.Drawing.Color c1 = paper.Color1, c2 = paper.Color2;

            BitmapData d = bmp.LockBits(new Rectangle(0, 0, w, h), ImageLockMode.ReadOnly, PixelFormat.Format24bppRgb);
            byte[] row = new byte[d.Stride];
            for (int y = 0; y < h; y++)
            {
                System.Runtime.InteropServices.Marshal.Copy(new IntPtr(d.Scan0.ToInt64() + (long)y * d.Stride), row, 0, d.Stride);
                for (int x = 0; x < w; x++)
                {
                    b[y * w + x] = row[x * 3];
                    g[y * w + x] = row[x * 3 + 1];
                    r[y * w + x] = row[x * 3 + 2];
                }
            }
            bmp.UnlockBits(d);

            PrintImage img = new PrintImage(h);
            for (int y = 0; y < h; y++)
            {
                for (int x = 0; x < w; x++)
                {
                    int i = y * w + x;
                    int kind;                   // 0 white, 1 first colour, 2 second colour
                    if (o.Dither)
                    {
                        kind = Nearest(r[i], g[i], b[i], useColor, c1, c2);
                        // error against the colour the paper really shows
                        float pr = 255, pg = 255, pb = 255;
                        if (kind == 1) { pr = c1.R; pg = c1.G; pb = c1.B; }
                        else if (kind == 2) { pr = c2.R; pg = c2.G; pb = c2.B; }
                        float er = Clamp(r[i]) - pr, eg = Clamp(g[i]) - pg, eb = Clamp(b[i]) - pb;
                        Diffuse(r, g, b, w, h, x + 1, y, er, eg, eb, 7f / 16f);
                        Diffuse(r, g, b, w, h, x - 1, y + 1, er, eg, eb, 3f / 16f);
                        Diffuse(r, g, b, w, h, x, y + 1, er, eg, eb, 5f / 16f);
                        Diffuse(r, g, b, w, h, x + 1, y + 1, er, eg, eb, 1f / 16f);
                    }
                    else
                    {
                        float lum = 0.299f * r[i] + 0.587f * g[i] + 0.114f * b[i];
                        bool second = useColor && paper.IsSecond(r[i], g[i], b[i]);
                        kind = second ? 2 : ((lum < o.Threshold) ? 1 : 0);
                    }

                    if (kind != 0)
                    {
                        int px = o.MirrorX ? (w - 1 - x) : x;
                        int py = y;
                        if (o.Rotate180) { px = w - 1 - px; py = h - 1 - y; }
                        img.Set(kind == 1 ? img.Black : img.Color, px, py);
                    }
                }
            }
            return img;
        }

        private static float Clamp(float v) { return v < 0 ? 0 : (v > 255 ? 255 : v); }

        private static float Dist(float r, float g, float b, System.Drawing.Color c)
        {
            return (c.R - r) * (c.R - r) + (c.G - g) * (c.G - g) + (c.B - b) * (c.B - b);
        }

        private static int Nearest(float r, float g, float b, bool useColor, System.Drawing.Color c1, System.Drawing.Color c2)
        {
            r = Clamp(r); g = Clamp(g); b = Clamp(b);
            float dw = (255 - r) * (255 - r) + (255 - g) * (255 - g) + (255 - b) * (255 - b);
            float dk = Dist(r, g, b, c1);
            float dc = Dist(r, g, b, c2);
            if (useColor && dc < dw && dc < dk) return 2;
            return (dk < dw) ? 1 : 0;
        }

        private static void Diffuse(float[] r, float[] g, float[] b, int w, int h, int x, int y, float er, float eg, float eb, float k)
        {
            if (x < 0 || x >= w || y >= h) return;
            int i = y * w + x;
            r[i] += er * k; g[i] += eg * k; b[i] += eb * k;
        }

        public static Bitmap RenderText(string text, Font font, StringAlignment align)
        {
            return RenderText(text, font, align, PaperType.Default);
        }

        // Renders text to a 384 wide bitmap. Lines that start with "[R]" are drawn in the second
        // colour of the paper, everything else in the first colour.
        public static Bitmap RenderText(string text, Font font, StringAlignment align, PaperType paper)
        {
            int w = Proto.HeadDots;
            string[] lines = text.Replace("\r\n", "\n").Replace('\r', '\n').Split('\n');
            using (Bitmap probe = new Bitmap(1, 1))
            using (Graphics pg = Graphics.FromImage(probe))
            using (StringFormat sf = new StringFormat(StringFormat.GenericTypographic))
            using (Brush b1 = new SolidBrush(paper.Color1))
            using (Brush b2 = new SolidBrush(paper.HasSecond ? paper.Color2 : paper.Color1))
            {
                sf.Alignment = align;
                sf.FormatFlags |= StringFormatFlags.MeasureTrailingSpaces;
                pg.TextRenderingHint = TextRenderingHint.AntiAliasGridFit;

                int[] heights = new int[lines.Length];
                int total = 4;
                int lineH = (int)Math.Ceiling(font.GetHeight(pg));
                for (int i = 0; i < lines.Length; i++)
                {
                    string s = Strip(lines[i]);
                    heights[i] = (s.Length == 0) ? lineH : Math.Max(lineH, (int)Math.Ceiling(pg.MeasureString(s, font, w, sf).Height));
                    total += heights[i];
                }

                Bitmap bmp = new Bitmap(w, total, PixelFormat.Format24bppRgb);
                using (Graphics g = Graphics.FromImage(bmp))
                {
                    g.Clear(System.Drawing.Color.White);
                    g.TextRenderingHint = TextRenderingHint.AntiAliasGridFit;
                    int y = 2;
                    for (int i = 0; i < lines.Length; i++)
                    {
                        bool second = lines[i].StartsWith("[R]", StringComparison.OrdinalIgnoreCase);
                        string s = Strip(lines[i]);
                        if (s.Length > 0)
                        {
                            g.DrawString(s, font, second ? b2 : b1, new RectangleF(0, y, w, heights[i] + 2), sf);
                        }
                        y += heights[i];
                    }
                }
                return bmp;
            }
        }

        private static string Strip(string line)
        {
            return line.StartsWith("[R]", StringComparison.OrdinalIgnoreCase) ? line.Substring(3) : line;
        }

        public static Bitmap TestPattern()
        {
            return TestPattern(PaperType.Default);
        }

        // Built-in pattern to check both colours, block boundaries and fine detail. On a single
        // colour paper the parts of the second colour are drawn in the first one.
        public static Bitmap TestPattern(PaperType paper)
        {
            int w = Proto.HeadDots;
            System.Drawing.Color c1 = paper.Color1;
            System.Drawing.Color c2 = paper.HasSecond ? paper.Color2 : paper.Color1;
            Bitmap bmp = new Bitmap(w, 400, PixelFormat.Format24bppRgb);
            using (Graphics g = Graphics.FromImage(bmp))
            using (Font f = new Font("Arial", 20, FontStyle.Bold, GraphicsUnit.Pixel))
            using (Brush b1 = new SolidBrush(c1))
            using (Brush b2 = new SolidBrush(c2))
            {
                g.Clear(System.Drawing.Color.White);
                g.DrawString(paper.En1, f, b1, 4, 4);
                if (paper.HasSecond) g.DrawString(paper.En2, f, b2, 200, 4);

                g.FillRectangle(b1, 0, 40, w, 24);                         // solid bars
                g.FillRectangle(b2, 0, 72, w, 24);

                for (int blk = 0; blk < 6; blk++)                          // one bar per DST block
                {
                    g.FillRectangle((blk % 2 == 0) ? b1 : b2, blk * 64 + 4, 108, 56, 30);
                }

                for (int y = 150; y < 200; y++)                            // checkerboard 4x4 dots
                {
                    for (int x = 0; x < w; x++)
                    {
                        if ((((x >> 2) + (y >> 2)) & 1) == 0) bmp.SetPixel(x, y, (x < w / 2) ? c1 : c2);
                    }
                }

                for (int x = 0; x < w; x += 2)                             // 1 dot vertical lines
                {
                    g.FillRectangle((x < w / 2) ? b1 : b2, x, 212, 1, 30);
                }
                for (int y = 254; y < 284; y += 2)                         // 1 dot horizontal lines
                {
                    g.FillRectangle(b1, 0, y, w / 2, 1);
                    g.FillRectangle(b2, w / 2, y, w / 2, 1);
                }

                g.FillRectangle(b1, 0, 296, 8, 96);                        // left / right edge marks
                g.FillRectangle(b2, w - 8, 296, 8, 96);
                g.DrawString("<- dot 1", f, b1, 14, 300);
                g.DrawString("dot 384 ->", f, b1, 230, 360);
            }
            return bmp;
        }
    }
}
