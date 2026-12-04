// PrinterLink.cs - transports (serial port / built-in simulator) and the request/response link
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO.Ports;
using System.Threading;

namespace ThermalPrinterGui
{
    public class PrinterException : Exception
    {
        public PrinterException(string msg) : base(msg) { }
    }

    public interface ITransport : IDisposable
    {
        void Write(byte[] data);
        // Reads whatever is available (blocking up to timeoutMs). Returns 0 on timeout.
        int Read(byte[] buffer, int timeoutMs);
    }

    public class SerialTransport : ITransport
    {
        private readonly SerialPort port;

        public SerialTransport(string portName)
        {
            port = new SerialPort(portName, 921600, Parity.None, 8, StopBits.One);
            port.Handshake = Handshake.None;
            port.ReadBufferSize = 65536;
            port.WriteBufferSize = 65536;
            port.WriteTimeout = 1000;
            port.Open();
            port.DiscardInBuffer();
        }

        public void Write(byte[] data)
        {
            port.Write(data, 0, data.Length);
        }

        public int Read(byte[] buffer, int timeoutMs)
        {
            port.ReadTimeout = Math.Max(1, timeoutMs);
            try
            {
                return port.Read(buffer, 0, buffer.Length);
            }
            catch (TimeoutException)
            {
                return 0;
            }
        }

        public void Dispose()
        {
            try { port.Close(); } catch (Exception) { }
            port.Dispose();
        }
    }

    // In-process model of the firmware protocol handler. Lets the GUI (and the
    // self test) run without the board. It does not model heat or motor timing,
    // only the protocol, the queue and a constant print speed.
    public class SimTransport : ITransport
    {
        private const int QueueLines = 48;
        private const int PrebufferLines = 16;
        private const double LinesPerSecond = 120.0;

        private readonly FrameParser parser = new FrameParser();
        private readonly Queue<byte> rx = new Queue<byte>();
        private readonly object sync = new object();
        private readonly Stopwatch clock = Stopwatch.StartNew();

        private PrinterConfig cfg = new PrinterConfig();
        private readonly Queue<byte[]> queue = new Queue<byte[]>();
        private byte state = Proto.StateIdle;
        private bool jobActive, jobEnd, started;
        private long linesPrinted;
        private double feedLinesLeft;
        private double lastMs;
        private double credit;

        // Every dot line the simulated printer has "printed" (96 bytes each).
        public readonly List<byte[]> Paper = new List<byte[]>();
        public int FedLines;

        private void Advance()
        {
            double now = clock.Elapsed.TotalMilliseconds;
            double dt = now - lastMs;
            lastMs = now;

            if (state == Proto.StatePrinting)
            {
                if (!started)
                {
                    if (queue.Count >= PrebufferLines || jobEnd) started = true;
                    else return;
                }
                credit += dt * LinesPerSecond / 1000.0;
                while (credit >= 1.0 && queue.Count > 0)
                {
                    Paper.Add(queue.Dequeue());
                    linesPrinted++;
                    credit -= 1.0;
                }
                if (queue.Count == 0)
                {
                    credit = 0;
                    if (jobEnd)
                    {
                        jobActive = false;
                        started = false;
                        state = (feedLinesLeft > 0) ? Proto.StateFeeding : Proto.StateIdle;
                    }
                }
            }
            else if (state == Proto.StateFeeding)
            {
                double n = dt * LinesPerSecond * 2.0 / 1000.0;
                feedLinesLeft -= n;
                if (feedLinesLeft <= 0)
                {
                    feedLinesLeft = 0;
                    state = Proto.StateIdle;
                }
            }
        }

        private byte[] Handle(Frame f)
        {
            byte[] p = f.Payload;
            byte[] r = new byte[] { Proto.ROk };

            Advance();
            switch (f.Cmd)
            {
                case Proto.CmdGetStatus:
                    {
                        PrinterStatus s = new PrinterStatus();
                        s.State = state;
                        s.Flags = (byte)(Proto.FlagPaper | (jobActive ? Proto.FlagJobActive | Proto.FlagHeadPower : 0)
                                         | (state != Proto.StateIdle ? Proto.FlagMotorOn : 0));
                        s.FwVersion = 1;
                        s.VpMillivolt = 7400;
                        s.TempC10 = 253;
                        s.QueueFree = QueueLines - queue.Count;
                        s.QueueUsed = queue.Count;
                        s.LinesPrinted = linesPrinted;
                        s.PulseBlackUs = 900;
                        s.PulseColorUs = 450;
                        s.VpLoadMinMv = (linesPrinted > 0) ? 6900 : 0;
                        byte[] sb = s.ToBytes();
                        r = new byte[1 + sb.Length];
                        Buffer.BlockCopy(sb, 0, r, 1, sb.Length);
                    }
                    break;

                case Proto.CmdSetConfig:
                case Proto.CmdGetConfig:
                    if (f.Cmd == Proto.CmdSetConfig)
                    {
                        if (p.Length != Proto.ConfigLen) { r[0] = Proto.RBadLength; break; }
                        cfg = PrinterConfig.Parse(p, 0);
                        cfg.Clamp();
                    }
                    {
                        byte[] cb = cfg.ToBytes();
                        r = new byte[1 + cb.Length];
                        Buffer.BlockCopy(cb, 0, r, 1, cb.Length);
                    }
                    break;

                case Proto.CmdFeed:
                    if (p.Length != 2) { r[0] = Proto.RBadLength; break; }
                    if (state != Proto.StateIdle) { r[0] = Proto.RBusy; break; }
                    feedLinesLeft = Proto.Get16(p, 0);
                    FedLines += Proto.Get16(p, 0);
                    if (feedLinesLeft > 0) state = Proto.StateFeeding;
                    break;

                case Proto.CmdPrintStart:
                    if (state != Proto.StateIdle) { r[0] = Proto.RBusy; break; }
                    queue.Clear();
                    linesPrinted = 0;
                    jobActive = true;
                    jobEnd = false;
                    started = false;
                    credit = 0;
                    feedLinesLeft = 0;
                    state = Proto.StatePrinting;
                    break;

                case Proto.CmdPrintData:
                    r = new byte[3];
                    if (p.Length < 1 || p[0] == 0 || p[0] > Proto.MaxLinesPerFrame || p.Length != 1 + p[0] * Proto.LineBytes)
                    {
                        r[0] = Proto.RBadLength;
                    }
                    else if (!jobActive || jobEnd)
                    {
                        r[0] = Proto.RNoJob;
                    }
                    else if (p[0] > QueueLines - queue.Count)
                    {
                        r[0] = Proto.RQueueFull;
                    }
                    else
                    {
                        for (int i = 0; i < p[0]; i++)
                        {
                            byte[] line = new byte[Proto.LineBytes];
                            Buffer.BlockCopy(p, 1 + i * Proto.LineBytes, line, 0, Proto.LineBytes);
                            for (int k = 0; k < Proto.HeadBytes; k++)
                            {
                                line[Proto.HeadBytes + k] &= (byte)~line[k];   // black wins, as in the firmware
                            }
                            queue.Enqueue(line);
                        }
                    }
                    Proto.Put16(r, 1, QueueLines - queue.Count);
                    break;

                case Proto.CmdPrintEnd:
                    if (p.Length != 2) { r[0] = Proto.RBadLength; break; }
                    if (!jobActive) { r[0] = Proto.RNoJob; break; }
                    feedLinesLeft = Math.Min(2000, (int)Proto.Get16(p, 0));
                    FedLines += (int)feedLinesLeft;
                    jobEnd = true;
                    break;

                case Proto.CmdCancel:
                    queue.Clear();
                    jobActive = false;
                    started = false;
                    feedLinesLeft = 0;
                    state = Proto.StateIdle;
                    break;

                case Proto.CmdClearError:
                    break;

                default:
                    r[0] = Proto.RBadCommand;
                    break;
            }
            return Proto.BuildFrame((byte)(f.Cmd | Proto.ResponseFlag), f.Seq, r);
        }

        public void Write(byte[] data)
        {
            lock (sync)
            {
                foreach (byte b in data)
                {
                    Frame f = parser.Feed(b);
                    if (f != null)
                    {
                        foreach (byte o in Handle(f)) rx.Enqueue(o);
                    }
                }
                Monitor.PulseAll(sync);
            }
        }

        public int Read(byte[] buffer, int timeoutMs)
        {
            lock (sync)
            {
                if (rx.Count == 0) Monitor.Wait(sync, timeoutMs);
                int n = 0;
                while (rx.Count > 0 && n < buffer.Length) buffer[n++] = rx.Dequeue();
                return n;
            }
        }

        public void Dispose() { }
    }

    // Request/response link. One transaction at a time (thread safe).
    public class PrinterLink : IDisposable
    {
        private readonly ITransport transport;
        private readonly FrameParser parser = new FrameParser();
        private readonly object sync = new object();
        private readonly byte[] rxBuf = new byte[4096];
        private byte seq;

        public PrinterLink(ITransport t)
        {
            transport = t;
        }

        public ITransport Transport { get { return transport; } }

        // Sends a command and returns the response payload (first byte = result code).
        // 'retries' must stay 0 for commands that are not idempotent (PRINT_DATA).
        public byte[] Transact(byte cmd, byte[] payload, int timeoutMs, int retries)
        {
            lock (sync)
            {
                for (int attempt = 0; ; attempt++)
                {
                    seq++;
                    parser.Reset();
                    transport.Write(Proto.BuildFrame(cmd, seq, payload));

                    Stopwatch sw = Stopwatch.StartNew();
                    while (sw.ElapsedMilliseconds < timeoutMs)
                    {
                        int n = transport.Read(rxBuf, (int)Math.Max(1, timeoutMs - sw.ElapsedMilliseconds));
                        for (int i = 0; i < n; i++)
                        {
                            Frame f = parser.Feed(rxBuf[i]);
                            if (f != null && f.Cmd == (byte)(cmd | Proto.ResponseFlag) && f.Seq == seq && f.Payload.Length >= 1)
                            {
                                return f.Payload;
                            }
                        }
                    }
                    if (attempt >= retries)
                    {
                        throw new PrinterException("프린터 응답 없음 (명령 0x" + cmd.ToString("X2") + ")");
                    }
                }
            }
        }

        private static void Check(byte[] resp, int minLen)
        {
            if (resp[0] != Proto.ROk) throw new PrinterException(Proto.ResultText(resp[0]));
            if (resp.Length < minLen) throw new PrinterException("응답 길이 오류");
        }

        public PrinterStatus GetStatus()
        {
            byte[] r = Transact(Proto.CmdGetStatus, null, 300, 2);
            Check(r, 1 + Proto.StatusLen);
            return PrinterStatus.Parse(r, 1);
        }

        public PrinterConfig GetConfig()
        {
            byte[] r = Transact(Proto.CmdGetConfig, null, 300, 2);
            Check(r, 1 + Proto.ConfigLen);
            return PrinterConfig.Parse(r, 1);
        }

        // Returns the configuration the printer actually uses (values may be clamped).
        public PrinterConfig SetConfig(PrinterConfig c)
        {
            byte[] r = Transact(Proto.CmdSetConfig, c.ToBytes(), 300, 2);
            Check(r, 1 + Proto.ConfigLen);
            return PrinterConfig.Parse(r, 1);
        }

        public byte Feed(int lines)
        {
            byte[] p = new byte[2];
            Proto.Put16(p, 0, lines);
            return Transact(Proto.CmdFeed, p, 300, 0)[0];
        }

        public byte PrintStart()
        {
            return Transact(Proto.CmdPrintStart, null, 500, 0)[0];
        }

        // Sends 'count' lines starting at 'firstLine' of the image. queueFree is updated from the answer.
        public byte PrintData(PrintImage img, int firstLine, int count, out int queueFree)
        {
            byte[] p = new byte[1 + count * Proto.LineBytes];
            p[0] = (byte)count;
            for (int i = 0; i < count; i++)
            {
                int y = firstLine + i;
                Buffer.BlockCopy(img.Black, y * Proto.HeadBytes, p, 1 + i * Proto.LineBytes, Proto.HeadBytes);
                Buffer.BlockCopy(img.Color, y * Proto.HeadBytes, p, 1 + i * Proto.LineBytes + Proto.HeadBytes, Proto.HeadBytes);
            }
            byte[] r = Transact(Proto.CmdPrintData, p, 500, 0);
            queueFree = (r.Length >= 3) ? Proto.Get16(r, 1) : 0;
            return r[0];
        }

        public byte PrintEnd(int feedAfterLines)
        {
            byte[] p = new byte[2];
            Proto.Put16(p, 0, feedAfterLines);
            return Transact(Proto.CmdPrintEnd, p, 300, 2)[0];
        }

        public void Cancel()
        {
            Transact(Proto.CmdCancel, null, 300, 2);
        }

        public void ClearError()
        {
            Transact(Proto.CmdClearError, null, 300, 2);
        }

        public void Dispose()
        {
            lock (sync)
            {
                transport.Dispose();
            }
        }
    }
}
