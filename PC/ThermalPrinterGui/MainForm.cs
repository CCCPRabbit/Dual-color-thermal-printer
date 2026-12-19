// MainForm.cs - main window of the dual colour thermal printer control program
using System;
using System.Collections.Generic;
using System.Drawing;
using System.IO;
using System.IO.Ports;
using System.Threading;
using System.Windows.Forms;

namespace ThermalPrinterGui
{
    public class MainForm : Form
    {
        private const string SimName = "시뮬레이터 (보드 없이 테스트)";
        private const double MmPerLine = 0.125;

        // connection
        private ComboBox cbPort;
        private Button btnRefresh, btnConnect;
        // status
        private Label lbState, lbError, lbVp, lbTemp, lbPaper, lbPlaten, lbQueue, lbPulse;
        // settings
        private NumericUpDown nuEBlack, nuEColor, nuTcBlack, nuTcColor, nuPps, nuMotor, nuMaxPulse;
        private CheckBox ckPlaten, ckReverse;
        private Button btnApply;
        // paper
        private ComboBox cbPaper;
        private Button btnPaperC1, btnPaperC2;
        private Label lbTextHint;
        private PaperType[] papers = PaperType.Presets();
        private bool sourceIsPattern = true;
        // manual
        private NumericUpDown nuFeedMm;
        private Button btnFeed, btnClearErr;
        // source
        private TabControl tabs;
        private Label lbFile;
        private NumericUpDown nuThreshold;
        private CheckBox ckDither, ckMirror, ckRotate;
        private TextBox tbText;
        private Button btnFont;
        private ComboBox cbAlign;
        private Font textFont = new Font("맑은 고딕", 28, FontStyle.Regular, GraphicsUnit.Pixel);
        // preview / print
        private PictureBox pbPreview;
        private Label lbInfo;
        private NumericUpDown nuFeedAfter;
        private Button btnPrint, btnCancel;
        private ProgressBar progress;
        private TextBox tbLog;

        private System.Windows.Forms.Timer statusTimer;
        private PrinterLink link;
        private Bitmap sourceBitmap;        // loaded image or test pattern (null in text mode)
        private PrintImage printImage;
        private Thread jobThread;
        private volatile bool cancelRequested;
        private volatile bool jobRunning;
        private int statusFailures;
        private bool loading;

        public MainForm()
        {
            Text = "듀얼컬러 열전사 프린터 제어 (LTP01 / STM32F103)";
            ClientSize = new Size(1040, 760);
            MinimumSize = new Size(900, 700);
            Font = new Font("맑은 고딕", 9f);
            StartPosition = FormStartPosition.CenterScreen;

            BuildUi();
            LoadSettings();
            RefreshPorts();
            UpdateUiState();
            RebuildImage();

            statusTimer = new System.Windows.Forms.Timer();
            statusTimer.Interval = 300;
            statusTimer.Tick += delegate { PollStatus(); };
            statusTimer.Start();
        }

        // Started with "--sim": connect to the built-in simulator and print the current image.
        public void RunSimulatorDemo()
        {
            Shown += delegate
            {
                cbPort.SelectedItem = SimName;
                ToggleConnection();
                StartPrint();
            };
        }

        // ------------------------------------------------------------------ UI

        private static Label MakeLabel(Control parent, string text, int x, int y, int w)
        {
            Label l = new Label();
            l.Text = text;
            l.SetBounds(x, y + 3, w, 18);
            parent.Controls.Add(l);
            return l;
        }

        private NumericUpDown MakeNum(Control parent, string label, string unit, int y, int min, int max, int val, int step)
        {
            Label caption = MakeLabel(parent, label, 10, y, 150);
            NumericUpDown n = new NumericUpDown();
            n.Minimum = min; n.Maximum = max; n.Value = val; n.Increment = step;
            n.SetBounds(165, y, 70, 23);
            n.Tag = caption;
            parent.Controls.Add(n);
            MakeLabel(parent, unit, 240, y, 50);
            return n;
        }

        private void BuildUi()
        {
            Panel left = new Panel();
            left.Dock = DockStyle.Left;
            left.Width = 320;
            left.Padding = new Padding(8);

            // ---- connection
            GroupBox gbConn = new GroupBox();
            gbConn.Text = "연결";
            gbConn.SetBounds(8, 6, 304, 84);
            cbPort = new ComboBox();
            cbPort.DropDownStyle = ComboBoxStyle.DropDownList;
            cbPort.SetBounds(10, 22, 206, 23);
            btnRefresh = new Button();
            btnRefresh.Text = "새로고침";
            btnRefresh.SetBounds(222, 21, 72, 25);
            btnRefresh.Click += delegate { RefreshPorts(); };
            btnConnect = new Button();
            btnConnect.Text = "연결";
            btnConnect.SetBounds(10, 50, 284, 27);
            btnConnect.Click += delegate { ToggleConnection(); };
            gbConn.Controls.AddRange(new Control[] { cbPort, btnRefresh, btnConnect });

            // ---- status
            GroupBox gbStat = new GroupBox();
            gbStat.Text = "프린터 상태";
            gbStat.SetBounds(8, 94, 304, 190);
            string[] names = { "상태", "오류", "VP 전압", "헤드 온도", "용지", "플래튼", "버퍼", "발열 시간" };
            Label[] vals = new Label[names.Length];
            for (int i = 0; i < names.Length; i++)
            {
                MakeLabel(gbStat, names[i], 10, 20 + i * 20, 70);
                vals[i] = MakeLabel(gbStat, "-", 85, 20 + i * 20, 210);
                vals[i].Font = new Font(Font, FontStyle.Bold);
            }
            lbState = vals[0]; lbError = vals[1]; lbVp = vals[2]; lbTemp = vals[3];
            lbPaper = vals[4]; lbPlaten = vals[5]; lbQueue = vals[6]; lbPulse = vals[7];

            // ---- settings
            GroupBox gbCfg = new GroupBox();
            gbCfg.Text = "인쇄 설정";
            gbCfg.SetBounds(8, 288, 304, 327);
            // paper: the colours it develops (preview, test pattern, which pixels go to the 2nd colour)
            MakeLabel(gbCfg, "용지 색", 10, 21, 50);
            cbPaper = new ComboBox();
            cbPaper.DropDownStyle = ComboBoxStyle.DropDownList;
            foreach (PaperType p in papers) cbPaper.Items.Add(p.Title);
            cbPaper.SelectedIndex = 0;
            cbPaper.SetBounds(62, 21, 138, 23);
            cbPaper.SelectedIndexChanged += delegate { OnPaperChanged(); };
            btnPaperC1 = new Button();
            btnPaperC1.SetBounds(206, 20, 42, 25);
            btnPaperC1.FlatStyle = FlatStyle.Flat;
            btnPaperC1.Click += delegate { PickPaperColor(1); };
            btnPaperC2 = new Button();
            btnPaperC2.SetBounds(252, 20, 42, 25);
            btnPaperC2.FlatStyle = FlatStyle.Flat;
            btnPaperC2.Click += delegate { PickPaperColor(2); };
            nuEBlack = MakeNum(gbCfg, "검정 에너지 (스텝당)", "µJ", 49, 50, 600, 500, 5);
            nuEColor = MakeNum(gbCfg, "오렌지 에너지 (스텝당)", "µJ", 76, 50, 600, 340, 5);
            nuTcBlack = MakeNum(gbCfg, "검정 온도계수", "nJ/℃", 103, 0, 6000, 2700, 50);
            nuTcColor = MakeNum(gbCfg, "오렌지 온도계수", "nJ/℃", 130, 0, 6000, 2700, 50);
            nuPps = MakeNum(gbCfg, "모터 최고 속도", "pps", 157, 200, 2400, 800, 50);
            nuMotor = MakeNum(gbCfg, "모터 전류", "mA", 184, 80, 450, 325, 5);
            nuMaxPulse = MakeNum(gbCfg, "발열 시간 상한", "µs", 211, 200, 4000, 3000, 100);
            ckPlaten = new CheckBox();
            ckPlaten.Text = "플래튼 센서 사용 (LTP01-245-12 전용)";
            ckPlaten.SetBounds(10, 240, 284, 20);
            ckReverse = new CheckBox();
            ckReverse.Text = "모터 방향 반전";
            ckReverse.SetBounds(10, 262, 284, 20);
            btnApply = new Button();
            btnApply.Text = "프린터에 적용";
            btnApply.SetBounds(10, 289, 284, 27);
            btnApply.Click += delegate { ApplyConfig(true); };
            gbCfg.Controls.AddRange(new Control[] { cbPaper, btnPaperC1, btnPaperC2, ckPlaten, ckReverse, btnApply });

            // ---- manual
            GroupBox gbMan = new GroupBox();
            gbMan.Text = "수동 조작";
            gbMan.SetBounds(8, 619, 304, 90);
            MakeLabel(gbMan, "용지 이송", 10, 23, 60);
            nuFeedMm = new NumericUpDown();
            nuFeedMm.Minimum = 1; nuFeedMm.Maximum = 300; nuFeedMm.Value = 10;
            nuFeedMm.SetBounds(75, 22, 60, 23);
            MakeLabel(gbMan, "mm", 140, 23, 30);
            btnFeed = new Button();
            btnFeed.Text = "이송";
            btnFeed.SetBounds(180, 21, 114, 25);
            btnFeed.Click += delegate { DoFeed(); };
            btnClearErr = new Button();
            btnClearErr.Text = "오류 해제";
            btnClearErr.SetBounds(10, 54, 284, 27);
            btnClearErr.Click += delegate { DoClearError(); };
            gbMan.Controls.AddRange(new Control[] { nuFeedMm, btnFeed, btnClearErr });

            left.Controls.AddRange(new Control[] { gbConn, gbStat, gbCfg, gbMan });

            // ---- right side
            Panel right = new Panel();
            right.Dock = DockStyle.Fill;
            right.Padding = new Padding(4, 8, 8, 8);

            tabs = new TabControl();
            tabs.Dock = DockStyle.Top;
            tabs.Height = 190;
            tabs.SelectedIndexChanged += delegate { RebuildImage(); };

            TabPage tpImg = new TabPage("이미지");
            Button btnOpen = new Button();
            btnOpen.Text = "이미지 열기...";
            btnOpen.SetBounds(10, 10, 120, 27);
            btnOpen.Click += delegate { OpenImage(); };
            Button btnPattern = new Button();
            btnPattern.Text = "패턴 불러오기";
            btnPattern.SetBounds(136, 10, 110, 27);
            btnPattern.Click += delegate
            {
                SetSource(ImageConv.TestPattern(CurrentPaper), "테스트 패턴");
                sourceIsPattern = true;
                Log(link != null
                    ? "테스트 패턴을 미리보기에 불러왔습니다. [인쇄]를 누르면 출력합니다."
                    : "테스트 패턴을 미리보기에 불러왔습니다. 프린터를 연결한 뒤 [인쇄]를 누르세요.");
            };
            lbFile = new Label();
            lbFile.Text = "테스트 패턴";
            lbFile.AutoEllipsis = true;
            lbFile.SetBounds(256, 15, 420, 18);
            MakeLabel(tpImg, "검정 임계값", 10, 48, 80);
            nuThreshold = new NumericUpDown();
            nuThreshold.Minimum = 1; nuThreshold.Maximum = 255; nuThreshold.Value = 128;
            nuThreshold.SetBounds(95, 47, 60, 23);
            nuThreshold.ValueChanged += delegate { RebuildImage(); };
            ckDither = MakeCheck(tpImg, "디더링 (사진용)", 10, 78, false);
            ckMirror = MakeCheck(tpImg, "좌우 반전", 10, 100, false);
            ckRotate = MakeCheck(tpImg, "180° 회전", 130, 100, false);
            tpImg.Controls.AddRange(new Control[] { btnOpen, btnPattern, lbFile, nuThreshold });

            TabPage tpTxt = new TabPage("텍스트");
            tbText = new TextBox();
            tbText.Multiline = true;
            tbText.ScrollBars = ScrollBars.Vertical;
            tbText.AcceptsReturn = true;
            tbText.Text = "듀얼컬러 프린터\r\n[R]이 줄은 2번째 색으로 인쇄\r\n검정 줄입니다.";
            tbText.SetBounds(10, 10, 440, 140);
            tbText.TextChanged += delegate { RebuildImage(); };
            btnFont = new Button();
            btnFont.Text = "글꼴...";
            btnFont.SetBounds(460, 10, 100, 27);
            btnFont.Click += delegate { ChooseFont(); };
            cbAlign = new ComboBox();
            cbAlign.DropDownStyle = ComboBoxStyle.DropDownList;
            cbAlign.Items.AddRange(new object[] { "왼쪽 정렬", "가운데 정렬", "오른쪽 정렬" });
            cbAlign.SelectedIndex = 0;
            cbAlign.SetBounds(460, 44, 100, 23);
            cbAlign.SelectedIndexChanged += delegate { RebuildImage(); };
            Label hint = new Label();
            lbTextHint = hint;
            hint.SetBounds(460, 76, 220, 40);
            tpTxt.Controls.AddRange(new Control[] { tbText, btnFont, cbAlign, hint });

            tabs.TabPages.Add(tpImg);
            tabs.TabPages.Add(tpTxt);

            // ---- bottom: print controls + log
            Panel bottom = new Panel();
            bottom.Size = new Size(700, 200);     // design size; anchored children stretch from here
            bottom.Dock = DockStyle.Bottom;
            btnPrint = new Button();
            btnPrint.Text = "인쇄";
            btnPrint.Font = new Font(Font.FontFamily, 11f, FontStyle.Bold);
            btnPrint.SetBounds(0, 8, 130, 34);
            btnPrint.Click += delegate { StartPrint(); };
            btnCancel = new Button();
            btnCancel.Text = "취소";
            btnCancel.SetBounds(136, 8, 80, 34);
            btnCancel.Click += delegate { cancelRequested = true; };
            MakeLabel(bottom, "인쇄 후 이송", 230, 14, 78);
            nuFeedAfter = new NumericUpDown();
            nuFeedAfter.Minimum = 0; nuFeedAfter.Maximum = 100; nuFeedAfter.Value = 15;
            nuFeedAfter.SetBounds(310, 13, 55, 23);
            MakeLabel(bottom, "mm", 368, 14, 30);
            progress = new ProgressBar();
            progress.SetBounds(404, 12, 296, 26);
            progress.Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right;
            tbLog = new TextBox();
            tbLog.Multiline = true;
            tbLog.ReadOnly = true;
            tbLog.ScrollBars = ScrollBars.Vertical;
            tbLog.BackColor = Color.White;
            tbLog.SetBounds(0, 50, 700, 146);
            tbLog.Anchor = AnchorStyles.Top | AnchorStyles.Bottom | AnchorStyles.Left | AnchorStyles.Right;
            bottom.Controls.AddRange(new Control[] { btnPrint, btnCancel, nuFeedAfter, progress, tbLog });

            // ---- preview
            Panel mid = new Panel();
            mid.Dock = DockStyle.Fill;
            lbInfo = new Label();
            lbInfo.Dock = DockStyle.Top;
            lbInfo.Height = 22;
            lbInfo.TextAlign = ContentAlignment.MiddleLeft;
            Panel scroll = new Panel();
            scroll.Dock = DockStyle.Fill;
            scroll.AutoScroll = true;
            scroll.BackColor = Color.FromArgb(120, 120, 120);
            scroll.BorderStyle = BorderStyle.FixedSingle;
            pbPreview = new PictureBox();
            pbPreview.SizeMode = PictureBoxSizeMode.AutoSize;
            pbPreview.Location = new Point(10, 10);
            scroll.Controls.Add(pbPreview);
            mid.Controls.Add(scroll);
            mid.Controls.Add(lbInfo);

            right.Controls.Add(mid);
            right.Controls.Add(bottom);
            right.Controls.Add(tabs);

            Controls.Add(right);
            Controls.Add(left);

            sourceBitmap = ImageConv.TestPattern(CurrentPaper);
            UpdatePaperUi();
        }

        private CheckBox MakeCheck(Control parent, string text, int x, int y, bool value)
        {
            CheckBox c = new CheckBox();
            c.Text = text;
            c.Checked = value;
            c.SetBounds(x, y, text.Length * 14 + 40, 20);
            c.CheckedChanged += delegate { RebuildImage(); };
            parent.Controls.Add(c);
            return c;
        }

        private void Log(string msg)
        {
            if (IsDisposed) return;
            if (InvokeRequired)
            {
                try { BeginInvoke(new Action<string>(Log), msg); } catch (Exception) { }
                return;
            }
            tbLog.AppendText(DateTime.Now.ToString("HH:mm:ss") + "  " + msg + "\r\n");
        }

        // --------------------------------------------------------------- paper

        private PaperType CurrentPaper
        {
            get
            {
                int i = (cbPaper != null) ? cbPaper.SelectedIndex : 0;
                return papers[(i >= 0 && i < papers.Length) ? i : 0];
            }
        }

        // Labels, colour buttons and the enabled state of the second colour follow the paper.
        private void UpdatePaperUi()
        {
            PaperType p = CurrentPaper;
            ((Label)nuEBlack.Tag).Text = p.Name1 + " 에너지 (스텝당)";
            ((Label)nuEColor.Tag).Text = p.Name2 + " 에너지 (스텝당)";
            ((Label)nuTcBlack.Tag).Text = p.Name1 + " 온도계수";
            ((Label)nuTcColor.Tag).Text = p.Name2 + " 온도계수";
            nuEColor.Enabled = p.HasSecond;
            nuTcColor.Enabled = p.HasSecond;
            btnPaperC1.BackColor = p.Color1;
            btnPaperC2.BackColor = p.HasSecond ? p.Color2 : SystemColors.Control;
            btnPaperC1.Enabled = p.Custom;
            btnPaperC2.Enabled = p.Custom;
            if (lbTextHint != null)
            {
                lbTextHint.Text = p.HasSecond
                    ? "줄 맨 앞에 [R] 을 붙이면\r\n그 줄은 " + p.Name2 + "(으)로 인쇄됩니다."
                    : "단색 용지입니다.\r\n[R] 줄도 " + p.Name1 + "(으)로 인쇄됩니다.";
            }
        }

        // The paper changed: redraw the built-in pattern in its colours and convert again.
        private void ApplyPaper()
        {
            UpdatePaperUi();
            if (sourceIsPattern)
            {
                if (sourceBitmap != null) sourceBitmap.Dispose();
                sourceBitmap = ImageConv.TestPattern(CurrentPaper);
            }
            RebuildImage();
        }

        private void OnPaperChanged()
        {
            if (loading || nuEBlack == null) return;
            ApplyPaper();
            SaveSettings();
        }

        // Custom paper only: choose the colour the paper develops.
        private void PickPaperColor(int which)
        {
            PaperType p = CurrentPaper;
            if (!p.Custom) return;
            using (ColorDialog dlg = new ColorDialog())
            {
                dlg.FullOpen = true;
                dlg.Color = (which == 1) ? p.Color1 : p.Color2;
                if (dlg.ShowDialog(this) != DialogResult.OK) return;
                if (which == 1) p.Color1 = dlg.Color; else p.Color2 = dlg.Color;
            }
            ApplyPaper();
            SaveSettings();
        }

        private void UpdateUiState()
        {
            bool connected = link != null;
            bool busy = jobRunning;
            btnConnect.Text = connected ? "연결 해제" : "연결";
            btnConnect.Enabled = !busy;
            cbPort.Enabled = !connected;
            btnRefresh.Enabled = !connected;
            btnApply.Enabled = connected && !busy;
            btnFeed.Enabled = connected && !busy;
            btnClearErr.Enabled = connected && !busy;
            btnPrint.Enabled = connected && !busy && printImage != null && printImage.Height > 0;
            btnCancel.Enabled = busy;
        }

        // ---------------------------------------------------------- connection

        private void RefreshPorts()
        {
            string prev = cbPort.SelectedItem as string;
            cbPort.Items.Clear();
            string[] ports = SerialPort.GetPortNames();
            Array.Sort(ports);
            foreach (string p in ports) cbPort.Items.Add(p);
            cbPort.Items.Add(SimName);
            int idx = (prev != null) ? cbPort.Items.IndexOf(prev) : -1;
            cbPort.SelectedIndex = (idx >= 0) ? idx : 0;
        }

        private void ToggleConnection()
        {
            if (link != null)
            {
                Disconnect("연결 해제");
                return;
            }
            string name = cbPort.SelectedItem as string;
            if (name == null) return;
            try
            {
                ITransport t = (name == SimName) ? (ITransport)new SimTransport() : new SerialTransport(name);
                PrinterLink l = new PrinterLink(t);
                PrinterStatus s;
                try
                {
                    s = l.GetStatus();
                }
                catch (Exception)
                {
                    l.Dispose();
                    throw;
                }
                link = l;
                statusFailures = 0;
                Log("연결됨: " + name + " (펌웨어 버전 " + s.FwVersion + ")");
                ShowStatus(s);
                ApplyConfig(false);
            }
            catch (Exception ex)
            {
                Log("연결 실패: " + ex.Message);
            }
            UpdateUiState();
        }

        private void Disconnect(string reason)
        {
            PrinterLink l = link;
            link = null;
            if (l != null)
            {
                try { l.Dispose(); } catch (Exception) { }
                Log(reason);
            }
            foreach (Label lb in new Label[] { lbState, lbError, lbVp, lbTemp, lbPaper, lbPlaten, lbQueue, lbPulse })
            {
                lb.Text = "-";
                lb.ForeColor = SystemColors.ControlText;
            }
            UpdateUiState();
        }

        private void PollStatus()
        {
            PrinterLink l = link;
            if (l == null || jobRunning) return;      // the print job reports status by itself
            try
            {
                ShowStatus(l.GetStatus());
                statusFailures = 0;
            }
            catch (Exception ex)
            {
                if (++statusFailures >= 3) Disconnect("연결 끊김: " + ex.Message);
            }
        }

        private void ShowStatus(PrinterStatus s)
        {
            if (InvokeRequired)
            {
                try { BeginInvoke(new Action<PrinterStatus>(ShowStatus), s); } catch (Exception) { }
                return;
            }
            lbState.Text = Proto.StateText(s.State);
            lbError.Text = Proto.ErrorText(s.Error);
            lbError.ForeColor = (s.Error != 0) ? Color.Red : SystemColors.ControlText;
            lbVp.Text = (s.VpMillivolt / 1000.0).ToString("0.00") + " V"
                + (s.VpLoadMinMv > 0 ? "  (가열 중 최저 " + (s.VpLoadMinMv / 1000.0).ToString("0.00") + " V)" : (s.HeadPower ? "  (헤드 전원 ON)" : ""));
            lbVp.ForeColor = (s.VpMillivolt < 4500 || s.VpMillivolt > 10000) ? Color.Red : SystemColors.ControlText;
            lbTemp.Text = (s.TempC10 == -32768) ? "서미스터 이상" : (s.TempC10 / 10.0).ToString("0.0") + " ℃";
            lbTemp.ForeColor = (s.TempC10 == -32768 || s.TempC10 >= 700) ? Color.Red : SystemColors.ControlText;
            lbPaper.Text = s.Paper ? "있음" : "없음";
            lbPaper.ForeColor = s.Paper ? SystemColors.ControlText : Color.Red;
            lbPlaten.Text = s.PlatenOpen ? "열림 (또는 센서 없음)" : "닫힘";
            lbQueue.Text = s.QueueUsed + " / " + (s.QueueUsed + s.QueueFree) + " 줄";
            PaperType pp = CurrentPaper;
            lbPulse.Text = pp.Name1 + " " + s.PulseBlackUs + " µs" + (pp.HasSecond ? ", " + pp.Name2 + " " + s.PulseColorUs + " µs" : "");
        }

        // ------------------------------------------------------------ settings

        private PrinterConfig ReadConfigFromUi()
        {
            PrinterConfig c = new PrinterConfig();
            c.EnergyBlackUj = (int)nuEBlack.Value;
            c.EnergyColorUj = (int)nuEColor.Value;
            c.TcBlackNj = (int)nuTcBlack.Value;
            c.TcColorNj = (int)nuTcColor.Value;
            c.MaxPps = (int)nuPps.Value;
            c.MotorMa = (int)nuMotor.Value;
            c.MaxPulseUs = (int)nuMaxPulse.Value;
            c.UsePlaten = ckPlaten.Checked;
            c.MotorReverse = ckReverse.Checked;
            return c;
        }

        private void ApplyConfig(bool verbose)
        {
            PrinterLink l = link;
            if (l == null) return;
            try
            {
                PrinterConfig used = l.SetConfig(ReadConfigFromUi());
                if (verbose)
                {
                    PaperType pp = CurrentPaper;
                    Log("설정 적용: " + pp.Name1 + " " + used.EnergyBlackUj + " µJ, " + (pp.HasSecond ? pp.Name2 + " " + used.EnergyColorUj + " µJ, " : "") +
                        used.MaxPps + " pps, " + used.MotorMa + " mA");
                }
                SaveSettings();
            }
            catch (Exception ex)
            {
                Log("설정 적용 실패: " + ex.Message);
            }
        }

        private string SettingsPath
        {
            get { return Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "settings.ini"); }
        }

        private void SaveSettings()
        {
            try
            {
                List<string> lines = new List<string>();
                lines.Add("e_black=" + nuEBlack.Value);
                lines.Add("e_color=" + nuEColor.Value);
                lines.Add("tc_black=" + nuTcBlack.Value);
                lines.Add("tc_color=" + nuTcColor.Value);
                lines.Add("max_pps=" + nuPps.Value);
                lines.Add("motor_ma=" + nuMotor.Value);
                lines.Add("max_pulse=" + nuMaxPulse.Value);
                lines.Add("use_platen=" + (ckPlaten.Checked ? 1 : 0));
                lines.Add("motor_reverse=" + (ckReverse.Checked ? 1 : 0));
                lines.Add("feed_after_mm=" + nuFeedAfter.Value);
                lines.Add("mirror=" + (ckMirror.Checked ? 1 : 0));
                lines.Add("rotate180=" + (ckRotate.Checked ? 1 : 0));
                lines.Add("paper=" + cbPaper.SelectedIndex);
                PaperType custom = papers[papers.Length - 1];
                lines.Add("paper_c1=" + ColorTranslator.ToHtml(Color.FromArgb(custom.Color1.R, custom.Color1.G, custom.Color1.B)));
                lines.Add("paper_c2=" + ColorTranslator.ToHtml(Color.FromArgb(custom.Color2.R, custom.Color2.G, custom.Color2.B)));
                File.WriteAllLines(SettingsPath, lines.ToArray());
            }
            catch (Exception) { }
        }

        private static void SetNum(NumericUpDown n, string v)
        {
            decimal d;
            if (decimal.TryParse(v, out d)) n.Value = Math.Max(n.Minimum, Math.Min(n.Maximum, d));
        }

        private void LoadSettings()
        {
            loading = true;
            try
            {
                if (File.Exists(SettingsPath))
                {
                    foreach (string line in File.ReadAllLines(SettingsPath))
                    {
                        int eq = line.IndexOf('=');
                        if (eq <= 0) continue;
                        string k = line.Substring(0, eq).Trim(), v = line.Substring(eq + 1).Trim();
                        switch (k)
                        {
                            case "e_black": SetNum(nuEBlack, v); break;
                            case "e_color": SetNum(nuEColor, v); break;
                            case "tc_black": SetNum(nuTcBlack, v); break;
                            case "tc_color": SetNum(nuTcColor, v); break;
                            case "max_pps": SetNum(nuPps, v); break;
                            case "motor_ma": SetNum(nuMotor, v); break;
                            case "max_pulse": SetNum(nuMaxPulse, v); break;
                            case "use_platen": ckPlaten.Checked = v == "1"; break;
                            case "motor_reverse": ckReverse.Checked = v == "1"; break;
                            case "feed_after_mm": SetNum(nuFeedAfter, v); break;
                            case "mirror": ckMirror.Checked = v == "1"; break;
                            case "rotate180": ckRotate.Checked = v == "1"; break;
                            case "paper":
                            {
                                int pi;
                                if (int.TryParse(v, out pi) && pi >= 0 && pi < papers.Length) cbPaper.SelectedIndex = pi;
                                break;
                            }
                            case "paper_c1": papers[papers.Length - 1].Color1 = ColorTranslator.FromHtml(v); break;
                            case "paper_c2": papers[papers.Length - 1].Color2 = ColorTranslator.FromHtml(v); break;
                        }
                    }
                }
            }
            catch (Exception) { }
            loading = false;
            ApplyPaper();
        }

        // -------------------------------------------------------------- manual

        private void DoFeed()
        {
            PrinterLink l = link;
            if (l == null) return;
            try
            {
                int lines = (int)Math.Round((double)nuFeedMm.Value / MmPerLine);
                byte r = l.Feed(lines);
                Log(r == Proto.ROk ? "용지 이송 " + nuFeedMm.Value + " mm" : "이송 실패: " + Proto.ResultText(r));
            }
            catch (Exception ex)
            {
                Log("이송 실패: " + ex.Message);
            }
        }

        private void DoClearError()
        {
            PrinterLink l = link;
            if (l == null) return;
            try
            {
                l.ClearError();
                Log("오류 해제");
            }
            catch (Exception ex)
            {
                Log("오류 해제 실패: " + ex.Message);
            }
        }

        // -------------------------------------------------------------- source

        private void SetSource(Bitmap bmp, string name)
        {
            if (sourceBitmap != null) sourceBitmap.Dispose();
            sourceBitmap = bmp;
            sourceIsPattern = false;
            lbFile.Text = name;
            RebuildImage();
        }

        private void OpenImage()
        {
            using (OpenFileDialog dlg = new OpenFileDialog())
            {
                dlg.Filter = "이미지 파일|*.png;*.bmp;*.jpg;*.jpeg;*.gif|모든 파일|*.*";
                if (dlg.ShowDialog(this) != DialogResult.OK) return;
                try
                {
                    Bitmap copy;
                    using (Image img = Image.FromFile(dlg.FileName))
                    {
                        copy = new Bitmap(img);       // detach from the file
                    }
                    SetSource(copy, Path.GetFileName(dlg.FileName));
                }
                catch (Exception ex)
                {
                    Log("이미지를 열 수 없음: " + ex.Message);
                }
            }
        }

        private void ChooseFont()
        {
            using (FontDialog dlg = new FontDialog())
            {
                dlg.Font = textFont;
                if (dlg.ShowDialog(this) != DialogResult.OK) return;
                textFont = dlg.Font;
                RebuildImage();
            }
        }

        private void RebuildImage()
        {
            if (loading || pbPreview == null || jobRunning) return;
            try
            {
                ConvertOptions o = new ConvertOptions();
                o.Threshold = (int)nuThreshold.Value;
                o.Dither = ckDither.Checked;
                o.MirrorX = ckMirror.Checked;
                o.Rotate180 = ckRotate.Checked;
                PaperType paper = CurrentPaper;
                o.Paper = paper;

                PrintImage img;
                if (tabs.SelectedIndex == 1)
                {
                    StringAlignment a = (cbAlign.SelectedIndex == 1) ? StringAlignment.Center
                                      : (cbAlign.SelectedIndex == 2) ? StringAlignment.Far : StringAlignment.Near;
                    ConvertOptions to = new ConvertOptions();
                    to.Threshold = 128;
                    to.MirrorX = o.MirrorX;
                    to.Rotate180 = o.Rotate180;
                    to.Paper = paper;
                    using (Bitmap t = ImageConv.RenderText(tbText.Text, textFont, a, paper))
                    {
                        img = ImageConv.Convert(t, to);
                    }
                }
                else
                {
                    if (sourceBitmap == null) return;
                    img = ImageConv.FromBitmap(sourceBitmap, o);
                }

                printImage = img;
                Image old = pbPreview.Image;
                pbPreview.Image = img.ToPreview(paper.Color1, paper.Color2);
                if (old != null) old.Dispose();
                lbInfo.Text = "미리보기: 384 × " + img.Height + " 도트 (" + (img.Height * MmPerLine).ToString("0.0") +
                              " mm),  " + paper.Name1 + " " + img.CountDots(img.Black) + " 도트" +
                              (paper.HasSecond ? ", " + paper.Name2 + " " + img.CountDots(img.Color) + " 도트" : "");
            }
            catch (Exception ex)
            {
                Log("이미지 변환 실패: " + ex.Message);
            }
            UpdateUiState();
        }

        // --------------------------------------------------------------- print

        private void StartPrint()
        {
            PrinterLink l = link;
            PrintImage img = printImage;
            if (l == null || img == null || jobRunning) return;

            PrinterConfig cfg = ReadConfigFromUi();
            int feedAfter = (int)Math.Round((double)nuFeedAfter.Value / MmPerLine);
            SaveSettings();

            cancelRequested = false;
            jobRunning = true;
            progress.Value = 0;
            UpdateUiState();

            jobThread = new Thread(delegate () { PrintJob(l, img, cfg, feedAfter); });
            jobThread.IsBackground = true;
            jobThread.Start();
        }

        private void SetProgress(int percent)
        {
            if (IsDisposed) return;
            try
            {
                BeginInvoke(new Action(delegate { progress.Value = Math.Max(0, Math.Min(100, percent)); }));
            }
            catch (Exception) { }
        }

        private void PrintJob(PrinterLink l, PrintImage img, PrinterConfig cfg, int feedAfterLines)
        {
            try
            {
                Log("인쇄 시작: " + img.Height + " 줄");
                l.SetConfig(cfg);

                byte r = l.PrintStart();
                if (r != Proto.ROk)
                {
                    PrinterStatus s0 = l.GetStatus();
                    ShowStatus(s0);
                    throw new PrinterException((r == Proto.RPrinterError) ? Proto.ErrorText(s0.Error) : Proto.ResultText(r));
                }

                int sent = 0;
                int lastStatusTick = Environment.TickCount;
                while (sent < img.Height)
                {
                    if (cancelRequested) throw new OperationCanceledException();

                    int n = Math.Min(4, img.Height - sent);
                    int free;
                    r = l.PrintData(img, sent, n, out free);
                    if (r == Proto.ROk)
                    {
                        sent += n;
                    }
                    else if (r != Proto.RQueueFull)
                    {
                        PrinterStatus se = l.GetStatus();
                        ShowStatus(se);
                        throw new PrinterException((se.Error != 0) ? Proto.ErrorText(se.Error) : Proto.ResultText(r));
                    }
                    if (free < 4) Thread.Sleep(15);        // printer buffer full: let it print

                    if (Environment.TickCount - lastStatusTick > 250)
                    {
                        lastStatusTick = Environment.TickCount;
                        PrinterStatus s = l.GetStatus();
                        ShowStatus(s);
                        SetProgress((int)(s.LinesPrinted * 100 / img.Height));
                    }
                }

                r = l.PrintEnd(feedAfterLines);
                if (r != Proto.ROk && r != Proto.RNoJob) throw new PrinterException(Proto.ResultText(r));

                // wait until everything is on paper
                int underruns = 0;
                int vpIdle = 0, vpLoadMin = 0;
                while (true)
                {
                    if (cancelRequested) throw new OperationCanceledException();
                    PrinterStatus s = l.GetStatus();
                    ShowStatus(s);
                    SetProgress((int)(s.LinesPrinted * 100 / img.Height));
                    underruns = s.Underruns;
                    vpIdle = s.VpMillivolt; vpLoadMin = s.VpLoadMinMv;
                    if (s.Error != 0) throw new PrinterException(Proto.ErrorText(s.Error));
                    if (s.State == Proto.StateIdle && !s.JobActive) break;
                    Thread.Sleep(100);
                }
                SetProgress(100);
                Log("인쇄 완료" + (underruns > 0 ? " (데이터 지연 " + underruns + "회 발생: 줄무늬가 생겼을 수 있음)" : ""));
                if (vpLoadMin > 0)
                {
                    Log("VP 전압: 대기 " + (vpIdle / 1000.0).ToString("0.00") + " V, 가열 중 최저 " + (vpLoadMin / 1000.0).ToString("0.00") + " V"
                        + (vpIdle - vpLoadMin > 500 ? "  ← 전압 강하가 큼: 전원 용량 부족 의심" : ""));
                }
            }
            catch (OperationCanceledException)
            {
                try { l.Cancel(); } catch (Exception) { }
                Log("인쇄 취소됨");
            }
            catch (Exception ex)
            {
                try { l.Cancel(); } catch (Exception) { }
                Log("인쇄 실패: " + ex.Message);
            }
            finally
            {
                jobRunning = false;
                try { BeginInvoke(new Action(UpdateUiState)); } catch (Exception) { }
            }
        }

        protected override void OnFormClosing(FormClosingEventArgs e)
        {
            cancelRequested = true;
            if (jobThread != null && jobThread.IsAlive) jobThread.Join(1500);
            SaveSettings();
            statusTimer.Stop();
            if (link != null)
            {
                try { link.Dispose(); } catch (Exception) { }
                link = null;
            }
            base.OnFormClosing(e);
        }
    }
}
