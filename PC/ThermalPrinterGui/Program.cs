// Program.cs - entry point. "--selftest <logfile>" runs protocol / conversion checks
// against the built-in simulator without opening a window.
using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Text;
using System.Threading;
using System.Windows.Forms;

namespace ThermalPrinterGui
{
    public static class Program
    {
        [STAThread]
        public static int Main(string[] args)
        {
            if (args.Length >= 1 && args[0] == "--selftest")
            {
                return SelfTest(args.Length >= 2 ? args[1] : "selftest.log");
            }
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            MainForm form = new MainForm();
            if (args.Length >= 1 && args[0] == "--sim") form.RunSimulatorDemo();   // connect to the simulator and print the test pattern
            Application.Run(form);
            return 0;
        }

        private static StringBuilder log;
        private static int failures;

        private static void Check(bool ok, string what)
        {
            log.AppendLine((ok ? "PASS  " : "FAIL  ") + what);
            if (!ok) failures++;
        }

        private static int SelfTest(string logPath)
        {
            log = new StringBuilder();
            failures = 0;
            try
            {
                // 1. CRC: known check value, and the firmware's nibble algorithm agrees with it
                byte[] v = Encoding.ASCII.GetBytes("123456789");
                Check(Proto.Crc16(v, 0, v.Length) == 0x29B1, "CRC16-CCITT-FALSE(\"123456789\") == 0x29B1");
                Random rnd = new Random(1234);
                bool same = true;
                for (int i = 0; i < 200; i++)
                {
                    byte[] d = new byte[rnd.Next(1, 900)];
                    rnd.NextBytes(d);
                    if (Proto.Crc16(d, 0, d.Length) != Proto.Crc16Nibble(d, 0, d.Length)) same = false;
                }
                Check(same && Proto.Crc16Nibble(v, 0, v.Length) == 0x29B1, "firmware nibble CRC matches bitwise CRC (200 random buffers)");

                // 2. Frame round trip with leading garbage and a corrupted frame in front
                byte[] payload = new byte[300];
                rnd.NextBytes(payload);
                byte[] good = Proto.BuildFrame(0x11, 7, payload);
                byte[] bad = (byte[])good.Clone();
                bad[20] ^= 0x40;
                FrameParser fp = new FrameParser();
                int frames = 0;
                Frame got = null;
                byte[][] stream = { new byte[] { 0x00, 0xA5, 0x12, 0xA5 }, bad, good };
                foreach (byte[] part in stream)
                {
                    foreach (byte b in part)
                    {
                        Frame f = fp.Feed(b);
                        if (f != null) { frames++; got = f; }
                    }
                }
                bool eq = got != null && got.Cmd == 0x11 && got.Seq == 7 && got.Payload.Length == payload.Length;
                for (int i = 0; eq && i < payload.Length; i++) eq = got.Payload[i] == payload[i];
                Check(frames == 1 && eq, "frame parser: garbage skipped, corrupted frame rejected, good frame decoded");

                // 3. Image conversion: black / red / white areas
                PrintImage conv;
                using (Bitmap src = new Bitmap(384, 30, PixelFormat.Format24bppRgb))
                {
                    using (Graphics g = Graphics.FromImage(src))
                    {
                        g.Clear(Color.White);
                        g.FillRectangle(Brushes.Black, 0, 0, 100, 10);
                        g.FillRectangle(Brushes.Red, 200, 10, 50, 10);
                    }
                    conv = ImageConv.FromBitmap(src, new ConvertOptions());
                    Check(conv.Height == 30 && conv.CountDots(conv.Black) == 1000 && conv.CountDots(conv.Color) == 500,
                          "conversion: 100x10 black -> 1000 black dots, 50x10 red -> 500 colour dots (got " +
                          conv.CountDots(conv.Black) + " / " + conv.CountDots(conv.Color) + ")");
                    Check(conv.Get(conv.Black, 0, 0) && conv.Black[0] == 0xFF && conv.Get(conv.Color, 200, 10) && !conv.Get(conv.Color, 199, 10),
                          "conversion: dot #1 is bit 7 of byte 0; colour area starts at x=200");

                    ConvertOptions mo = new ConvertOptions();
                    mo.MirrorX = true;
                    PrintImage mir = ImageConv.FromBitmap(src, mo);
                    Check(mir.Get(mir.Black, 383, 0) && !mir.Get(mir.Black, 0, 0) && mir.Get(mir.Color, 183, 10), "conversion: mirror option");

                    ConvertOptions no = new ConvertOptions();
                    no.UseColor = false;
                    PrintImage mono = ImageConv.FromBitmap(src, no);
                    Check(mono.CountDots(mono.Color) == 0 && mono.CountDots(mono.Black) == 1500, "conversion: colour off -> red prints black (luminance 76 < 128)");
                }

                // 4. Text rendering produces both colours
                using (Font f = new Font("Arial", 24, FontStyle.Regular, GraphicsUnit.Pixel))
                using (Bitmap t = ImageConv.RenderText("ABC\n[R]RED\n", f, StringAlignment.Near))
                {
                    PrintImage ti = ImageConv.Convert(t, new ConvertOptions());
                    Check(t.Width == 384 && ti.CountDots(ti.Black) > 50 && ti.CountDots(ti.Color) > 50,
                          "text: black line and [R] line rendered (" + ti.CountDots(ti.Black) + " / " + ti.CountDots(ti.Color) + " dots, height " + ti.Height + ")");
                }

                // 5. Full job through the simulator: config, flow control, completion, data integrity
                PrintImage job;
                using (Bitmap pat = ImageConv.TestPattern())
                {
                    job = ImageConv.FromBitmap(pat, new ConvertOptions());
                }
                Check(job.Height == 400 && job.CountDots(job.Black) > 5000 && job.CountDots(job.Color) > 5000, "test pattern has both colours");

                SimTransport sim = new SimTransport();
                using (PrinterLink link = new PrinterLink(sim))
                {
                    PrinterStatus s = link.GetStatus();
                    Check(s.State == Proto.StateIdle && s.QueueFree == 48 && s.Paper, "sim: idle status");

                    PrinterConfig c = new PrinterConfig();
                    c.EnergyBlackUj = 9999;
                    c.MaxPps = 10;
                    c.MotorReverse = true;
                    PrinterConfig used = link.SetConfig(c);
                    Check(used.EnergyBlackUj == 600 && used.MaxPps == 200 && used.MotorReverse && !used.UsePlaten, "sim: SET_CONFIG clamps and echoes");

                    int free;
                    Check(link.PrintData(job, 0, 4, out free) == Proto.RNoJob, "sim: PRINT_DATA without job is refused");
                    Check(link.PrintStart() == Proto.ROk, "sim: PRINT_START");
                    Check(link.PrintStart() == Proto.RBusy && link.Feed(10) == Proto.RBusy, "sim: second PRINT_START / FEED while printing -> busy");

                    int sent = 0, fullCount = 0;
                    while (sent < job.Height)
                    {
                        int n = Math.Min(4, job.Height - sent);
                        byte r = link.PrintData(job, sent, n, out free);
                        if (r == Proto.ROk) sent += n;
                        else if (r == Proto.RQueueFull) { fullCount++; Thread.Sleep(5); }
                        else { Check(false, "sim: unexpected PRINT_DATA result " + r); break; }
                    }
                    Check(sent == job.Height && fullCount > 0, "sim: all lines accepted, flow control exercised (" + fullCount + " queue-full answers)");
                    Check(link.PrintEnd(40) == Proto.ROk, "sim: PRINT_END");

                    int waited = 0;
                    while (waited < 15000)
                    {
                        s = link.GetStatus();
                        if (s.State == Proto.StateIdle && !s.JobActive) break;
                        Thread.Sleep(50);
                        waited += 50;
                    }
                    Check(s.State == Proto.StateIdle && s.LinesPrinted == job.Height, "sim: job finished, lines printed = " + s.LinesPrinted);

                    bool identical = sim.Paper.Count == job.Height;
                    for (int y = 0; identical && y < job.Height; y++)
                    {
                        for (int k = 0; k < Proto.HeadBytes; k++)
                        {
                            if (sim.Paper[y][k] != job.Black[y * Proto.HeadBytes + k] ||
                                sim.Paper[y][Proto.HeadBytes + k] != job.Color[y * Proto.HeadBytes + k]) { identical = false; break; }
                        }
                    }
                    Check(identical, "sim: printed lines are identical to the source image (both planes, in order)");
                    Check(link.Feed(80) == Proto.ROk && sim.FedLines == 120, "sim: FEED accepted after the job");
                }
            }
            catch (Exception ex)
            {
                log.AppendLine("EXCEPTION  " + ex);
                failures++;
            }

            log.AppendLine(failures == 0 ? "SELFTEST OK" : "SELFTEST FAILED: " + failures);
            File.WriteAllText(logPath, log.ToString());
            return failures == 0 ? 0 : 1;
        }
    }
}
