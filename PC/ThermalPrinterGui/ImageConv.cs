// ImageConv.cs - converts bitmaps / text into the printer's two bit planes (black + colour)
using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Drawing.Text;

namespace ThermalPrinterGui
{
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
        public Bitmap ToPreview(System.Drawing.Color secondColor)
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
                        if (Get(Black, x, y)) { r = g = b = 20; }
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
        public int Threshold = 128;        // luminance below this prints black
        public bool UseColor = true;       // detect red / orange pixels and print them in the second colour
        public bool Dither = false;        // Floyd-Steinberg error diffusion
        public bool MirrorX = false;       // flip left/right
        public bool Rotate180 = false;
    }

    public static class ImageConv
    {
        // Second colour of the paper as it is drawn in source bitmaps (test pattern, text).
        public static readonly System.Drawing.Color Orange = System.Drawing.Color.FromArgb(255, 128, 0);
        private static readonly Brush OrangeBrush = new SolidBrush(Orange);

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
                    int kind;                   // 0 white, 1 black, 2 colour
                    if (o.Dither)
                    {
                        kind = Nearest(r[i], g[i], b[i], o.UseColor);
                        float pr = (kind == 1) ? 0 : 255, pg = (kind == 0) ? 255 : ((kind == 2) ? Orange.G : 0), pb = (kind == 0) ? 255 : 0;
                        float er = Clamp(r[i]) - pr, eg = Clamp(g[i]) - pg, eb = Clamp(b[i]) - pb;
                        Diffuse(r, g, b, w, h, x + 1, y, er, eg, eb, 7f / 16f);
                        Diffuse(r, g, b, w, h, x - 1, y + 1, er, eg, eb, 3f / 16f);
                        Diffuse(r, g, b, w, h, x, y + 1, er, eg, eb, 5f / 16f);
                        Diffuse(r, g, b, w, h, x + 1, y + 1, er, eg, eb, 1f / 16f);
                    }
                    else
                    {
                        float lum = 0.299f * r[i] + 0.587f * g[i] + 0.114f * b[i];
                        bool reddish = o.UseColor && (r[i] - Math.Max(g[i], b[i]) >= 60f) && (r[i] >= 100f);
                        kind = reddish ? 2 : ((lum < o.Threshold) ? 1 : 0);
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

        private static int Nearest(float r, float g, float b, bool useColor)
        {
            r = Clamp(r); g = Clamp(g); b = Clamp(b);
            float dw = (255 - r) * (255 - r) + (255 - g) * (255 - g) + (255 - b) * (255 - b);
            float dk = r * r + g * g + b * b;
            float dc = (Orange.R - r) * (Orange.R - r) + (Orange.G - g) * (Orange.G - g) + (Orange.B - b) * (Orange.B - b);
            if (useColor && dc < dw && dc < dk) return 2;
            return (dk < dw) ? 1 : 0;
        }

        private static void Diffuse(float[] r, float[] g, float[] b, int w, int h, int x, int y, float er, float eg, float eb, float k)
        {
            if (x < 0 || x >= w || y >= h) return;
            int i = y * w + x;
            r[i] += er * k; g[i] += eg * k; b[i] += eb * k;
        }

        // Renders text to a 384 wide bitmap. Lines that start with "[R]" are drawn in orange
        // (printed in the second colour), everything else in black.
        public static Bitmap RenderText(string text, Font font, StringAlignment align)
        {
            int w = Proto.HeadDots;
            string[] lines = text.Replace("\r\n", "\n").Replace('\r', '\n').Split('\n');
            using (Bitmap probe = new Bitmap(1, 1))
            using (Graphics pg = Graphics.FromImage(probe))
            using (StringFormat sf = new StringFormat(StringFormat.GenericTypographic))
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
                        bool red = lines[i].StartsWith("[R]", StringComparison.OrdinalIgnoreCase);
                        string s = Strip(lines[i]);
                        if (s.Length > 0)
                        {
                            g.DrawString(s, font, red ? OrangeBrush : Brushes.Black, new RectangleF(0, y, w, heights[i] + 2), sf);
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

        // Built-in pattern to check both colours, block boundaries and fine detail.
        public static Bitmap TestPattern()
        {
            int w = Proto.HeadDots;
            Bitmap bmp = new Bitmap(w, 400, PixelFormat.Format24bppRgb);
            using (Graphics g = Graphics.FromImage(bmp))
            using (Font f = new Font("Arial", 20, FontStyle.Bold, GraphicsUnit.Pixel))
            {
                g.Clear(System.Drawing.Color.White);
                g.DrawString("BLACK", f, Brushes.Black, 4, 4);
                g.DrawString("ORANGE", f, OrangeBrush, 200, 4);

                g.FillRectangle(Brushes.Black, 0, 40, w, 24);              // solid bars
                g.FillRectangle(OrangeBrush, 0, 72, w, 24);

                for (int blk = 0; blk < 6; blk++)                          // one bar per DST block
                {
                    g.FillRectangle((blk % 2 == 0) ? Brushes.Black : OrangeBrush, blk * 64 + 4, 108, 56, 30);
                }

                for (int y = 150; y < 200; y++)                            // checkerboard 4x4 dots
                {
                    for (int x = 0; x < w; x++)
                    {
                        if ((((x >> 2) + (y >> 2)) & 1) == 0) bmp.SetPixel(x, y, (x < w / 2) ? System.Drawing.Color.Black : Orange);
                    }
                }

                for (int x = 0; x < w; x += 2)                             // 1 dot vertical lines
                {
                    g.FillRectangle((x < w / 2) ? Brushes.Black : OrangeBrush, x, 212, 1, 30);
                }
                for (int y = 254; y < 284; y += 2)                         // 1 dot horizontal lines
                {
                    g.FillRectangle(Brushes.Black, 0, y, w / 2, 1);
                    g.FillRectangle(OrangeBrush, w / 2, y, w / 2, 1);
                }

                g.FillRectangle(Brushes.Black, 0, 296, 8, 96);             // left / right edge marks
                g.FillRectangle(OrangeBrush, w - 8, 296, 8, 96);
                g.DrawString("<- dot 1", f, Brushes.Black, 14, 300);
                g.DrawString("dot 384 ->", f, Brushes.Black, 230, 360);
            }
            return bmp;
        }
    }
}
