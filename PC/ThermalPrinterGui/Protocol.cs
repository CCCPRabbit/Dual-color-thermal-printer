// Protocol.cs - PC side mirror of STM32/Thermal_Printer/Core/Inc/protocol.h
//
// Frame: 0xA5 0x5A | CMD | SEQ | LEN_L | LEN_H | PAYLOAD | CRC_L | CRC_H
// CRC16-CCITT-FALSE over CMD..PAYLOAD. Responses use CMD|0x80 and start with a result byte.
using System;
using System.Collections.Generic;

namespace ThermalPrinterGui
{
    public static class Proto
    {
        public const byte Sync1 = 0xA5;
        public const byte Sync2 = 0x5A;
        public const int MaxPayload = 800;

        public const int HeadDots = 384;
        public const int HeadBytes = 48;
        public const int LineBytes = 96;          // black plane + colour plane
        public const int MaxLinesPerFrame = 8;

        public const byte CmdGetStatus = 0x01;
        public const byte CmdSetConfig = 0x02;
        public const byte CmdGetConfig = 0x03;
        public const byte CmdFeed = 0x04;
        public const byte CmdPrintStart = 0x10;
        public const byte CmdPrintData = 0x11;
        public const byte CmdPrintEnd = 0x12;
        public const byte CmdCancel = 0x13;
        public const byte CmdClearError = 0x14;
        public const byte ResponseFlag = 0x80;

        public const byte ROk = 0;
        public const byte RBadCommand = 1;
        public const byte RBadLength = 2;
        public const byte RBusy = 3;
        public const byte RQueueFull = 4;
        public const byte RNoJob = 5;
        public const byte RPrinterError = 6;

        public const byte StateIdle = 0;
        public const byte StatePrinting = 1;
        public const byte StateFeeding = 2;
        public const byte StateCooling = 3;

        public const byte FlagPaper = 0x01;
        public const byte FlagPlatenOpen = 0x02;
        public const byte FlagHeadPower = 0x04;
        public const byte FlagMotorOn = 0x08;
        public const byte FlagJobActive = 0x10;

        public const byte CfgUsePlaten = 0x01;
        public const byte CfgMotorReverse = 0x02;

        public const int StatusLen = 24;
        public const int ConfigLen = 16;

        public static ushort Crc16(byte[] data, int offset, int count)
        {
            ushort crc = 0xFFFF;
            for (int i = 0; i < count; i++)
            {
                crc ^= (ushort)(data[offset + i] << 8);
                for (int b = 0; b < 8; b++)
                {
                    crc = (ushort)(((crc & 0x8000) != 0) ? ((crc << 1) ^ 0x1021) : (crc << 1));
                }
            }
            return crc;
        }

        // Same algorithm as the firmware (nibble table); used by the self test to
        // prove that both implementations agree.
        public static ushort Crc16Nibble(byte[] data, int offset, int count)
        {
            ushort[] tbl =
            {
                0x0000, 0x1021, 0x2042, 0x3063, 0x4084, 0x50A5, 0x60C6, 0x70E7,
                0x8108, 0x9129, 0xA14A, 0xB16B, 0xC18C, 0xD1AD, 0xE1CE, 0xF1EF
            };
            ushort crc = 0xFFFF;
            for (int i = 0; i < count; i++)
            {
                byte b = data[offset + i];
                crc = (ushort)((crc << 4) ^ tbl[((crc >> 12) ^ (b >> 4)) & 0x0F]);
                crc = (ushort)((crc << 4) ^ tbl[((crc >> 12) ^ b) & 0x0F]);
            }
            return crc;
        }

        public static byte[] BuildFrame(byte cmd, byte seq, byte[] payload)
        {
            int len = (payload == null) ? 0 : payload.Length;
            if (len > MaxPayload) throw new ArgumentException("payload too long");
            byte[] f = new byte[len + 8];
            f[0] = Sync1;
            f[1] = Sync2;
            f[2] = cmd;
            f[3] = seq;
            f[4] = (byte)(len & 0xFF);
            f[5] = (byte)(len >> 8);
            if (len > 0) Buffer.BlockCopy(payload, 0, f, 6, len);
            ushort crc = Crc16(f, 2, len + 4);
            f[6 + len] = (byte)(crc & 0xFF);
            f[7 + len] = (byte)(crc >> 8);
            return f;
        }

        public static ushort Get16(byte[] p, int o) { return (ushort)(p[o] | (p[o + 1] << 8)); }
        public static void Put16(byte[] p, int o, int v) { p[o] = (byte)(v & 0xFF); p[o + 1] = (byte)((v >> 8) & 0xFF); }

        public static string ResultText(byte r)
        {
            switch (r)
            {
                case ROk: return "정상";
                case RBadCommand: return "알 수 없는 명령";
                case RBadLength: return "데이터 길이 오류";
                case RBusy: return "프린터 동작 중";
                case RQueueFull: return "버퍼 가득 참";
                case RNoJob: return "진행 중인 작업 없음";
                case RPrinterError: return "프린터 오류";
                default: return "결과 코드 " + r;
            }
        }

        public static string ErrorText(byte e)
        {
            switch (e)
            {
                case 0: return "없음";
                case 1: return "용지 없음";
                case 2: return "플래튼(커버) 열림";
                case 3: return "헤드 과열";
                case 4: return "서미스터 이상(단선/단락)";
                case 5: return "VP 전압 범위 벗어남(4.5~10V)";
                case 6: return "데이터 수신 시간 초과";
                case 7: return "헤드 SPI 전송 실패";
                default: return "오류 코드 " + e;
            }
        }

        public static string StateText(byte s)
        {
            switch (s)
            {
                case StateIdle: return "대기";
                case StatePrinting: return "인쇄 중";
                case StateFeeding: return "용지 이송 중";
                case StateCooling: return "헤드 냉각 대기";
                default: return "상태 " + s;
            }
        }
    }

    public class Frame
    {
        public byte Cmd;
        public byte Seq;
        public byte[] Payload;
    }

    // Byte-by-byte frame decoder (same state machine as the firmware).
    public class FrameParser
    {
        private int state;
        private readonly byte[] hdr = new byte[4];
        private byte[] payload;
        private int pos;
        private int len;
        private int crcLow;

        public void Reset() { state = 0; }

        // Returns a frame when 'b' completes a valid one, otherwise null.
        public Frame Feed(byte b)
        {
            switch (state)
            {
                case 0:
                    if (b == Proto.Sync1) state = 1;
                    break;
                case 1:
                    if (b == Proto.Sync2) { state = 2; pos = 0; }
                    else if (b != Proto.Sync1) state = 0;
                    break;
                case 2:
                    hdr[pos++] = b;
                    if (pos == 4)
                    {
                        len = hdr[2] | (hdr[3] << 8);
                        pos = 0;
                        if (len > Proto.MaxPayload) { state = 0; break; }
                        payload = new byte[len];
                        state = (len == 0) ? 4 : 3;
                    }
                    break;
                case 3:
                    payload[pos++] = b;
                    if (pos == len) { pos = 0; state = 4; }
                    break;
                case 4:
                    if (pos == 0) { crcLow = b; pos = 1; }
                    else
                    {
                        state = 0;
                        byte[] tmp = new byte[4 + len];
                        Buffer.BlockCopy(hdr, 0, tmp, 0, 4);
                        Buffer.BlockCopy(payload, 0, tmp, 4, len);
                        int crc = crcLow | (b << 8);
                        if (crc == Proto.Crc16(tmp, 0, tmp.Length))
                        {
                            Frame f = new Frame();
                            f.Cmd = hdr[0];
                            f.Seq = hdr[1];
                            f.Payload = payload;
                            return f;
                        }
                    }
                    break;
            }
            return null;
        }
    }

    public class PrinterStatus
    {
        public byte State, Error, Flags, FwVersion;
        public int VpMillivolt;
        public int TempC10;             // -32768 = thermistor fault
        public int QueueFree, QueueUsed;
        public long LinesPrinted;
        public int Underruns;
        public int PulseBlackUs, PulseColorUs;
        public int VpLoadMinMv;         // lowest VP during a head pulse in this job, 0 = none

        public bool Paper { get { return (Flags & Proto.FlagPaper) != 0; } }
        public bool PlatenOpen { get { return (Flags & Proto.FlagPlatenOpen) != 0; } }
        public bool HeadPower { get { return (Flags & Proto.FlagHeadPower) != 0; } }
        public bool MotorOn { get { return (Flags & Proto.FlagMotorOn) != 0; } }
        public bool JobActive { get { return (Flags & Proto.FlagJobActive) != 0; } }

        public static PrinterStatus Parse(byte[] p, int o)
        {
            PrinterStatus s = new PrinterStatus();
            s.State = p[o];
            s.Error = p[o + 1];
            s.Flags = p[o + 2];
            s.FwVersion = p[o + 3];
            s.VpMillivolt = Proto.Get16(p, o + 4);
            s.TempC10 = (short)Proto.Get16(p, o + 6);
            s.QueueFree = Proto.Get16(p, o + 8);
            s.QueueUsed = Proto.Get16(p, o + 10);
            s.LinesPrinted = (uint)(p[o + 12] | (p[o + 13] << 8) | (p[o + 14] << 16) | (p[o + 15] << 24));
            s.Underruns = Proto.Get16(p, o + 16);
            s.PulseBlackUs = Proto.Get16(p, o + 18);
            s.PulseColorUs = Proto.Get16(p, o + 20);
            s.VpLoadMinMv = Proto.Get16(p, o + 22);
            return s;
        }

        public byte[] ToBytes()
        {
            byte[] p = new byte[Proto.StatusLen];
            p[0] = State; p[1] = Error; p[2] = Flags; p[3] = FwVersion;
            Proto.Put16(p, 4, VpMillivolt);
            Proto.Put16(p, 6, TempC10);
            Proto.Put16(p, 8, QueueFree);
            Proto.Put16(p, 10, QueueUsed);
            p[12] = (byte)(LinesPrinted & 0xFF); p[13] = (byte)((LinesPrinted >> 8) & 0xFF);
            p[14] = (byte)((LinesPrinted >> 16) & 0xFF); p[15] = (byte)((LinesPrinted >> 24) & 0xFF);
            Proto.Put16(p, 16, Underruns);
            Proto.Put16(p, 18, PulseBlackUs);
            Proto.Put16(p, 20, PulseColorUs);
            Proto.Put16(p, 22, VpLoadMinMv);
            return p;
        }
    }

    public class PrinterConfig
    {
        public int EnergyBlackUj = 500;     // uJ per motor step (4 steps per dot line)
        public int EnergyColorUj = 340;     // uJ per motor step (round robin)
        public int TcBlackNj = 2700;        // nJ per deg C
        public int TcColorNj = 2700;
        public int MaxPps = 800;
        public int MotorMa = 325;
        public int MaxPulseUs = 3000;
        public bool UsePlaten = false;
        public bool MotorReverse = false;

        public byte[] ToBytes()
        {
            byte[] p = new byte[Proto.ConfigLen];
            Proto.Put16(p, 0, EnergyBlackUj);
            Proto.Put16(p, 2, EnergyColorUj);
            Proto.Put16(p, 4, TcBlackNj);
            Proto.Put16(p, 6, TcColorNj);
            Proto.Put16(p, 8, MaxPps);
            Proto.Put16(p, 10, MotorMa);
            Proto.Put16(p, 12, MaxPulseUs);
            p[14] = (byte)((UsePlaten ? Proto.CfgUsePlaten : 0) | (MotorReverse ? Proto.CfgMotorReverse : 0));
            return p;
        }

        public static PrinterConfig Parse(byte[] p, int o)
        {
            PrinterConfig c = new PrinterConfig();
            c.EnergyBlackUj = Proto.Get16(p, o + 0);
            c.EnergyColorUj = Proto.Get16(p, o + 2);
            c.TcBlackNj = Proto.Get16(p, o + 4);
            c.TcColorNj = Proto.Get16(p, o + 6);
            c.MaxPps = Proto.Get16(p, o + 8);
            c.MotorMa = Proto.Get16(p, o + 10);
            c.MaxPulseUs = Proto.Get16(p, o + 12);
            c.UsePlaten = (p[o + 14] & Proto.CfgUsePlaten) != 0;
            c.MotorReverse = (p[o + 14] & Proto.CfgMotorReverse) != 0;
            return c;
        }

        // Same limits as Printer_SetConfig() in the firmware.
        public void Clamp()
        {
            EnergyBlackUj = Math.Max(50, Math.Min(600, EnergyBlackUj));
            EnergyColorUj = Math.Max(50, Math.Min(600, EnergyColorUj));
            TcBlackNj = Math.Max(0, Math.Min(6000, TcBlackNj));
            TcColorNj = Math.Max(0, Math.Min(6000, TcColorNj));
            MaxPps = Math.Max(200, Math.Min(2400, MaxPps));
            MotorMa = Math.Max(80, Math.Min(450, MotorMa));
            MaxPulseUs = Math.Max(200, Math.Min(4000, MaxPulseUs));
        }
    }
}
