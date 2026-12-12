using System;
using System.Collections.Generic;
using System.Drawing;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Windows.Forms;
using Microsoft.Win32;

namespace FormatInfoApp
{
    public class CodecCheckResult
    {
        public string Format { get; set; } = "";
        public string Category { get; set; } = "";
        public string Status { get; set; } = "";
        public string Provider { get; set; } = "";
    }

    public class MainForm : Form
    {
        private DataGridView _grid;
        private Button _btnRefresh;
        private Button _btnTestFile;
        private PictureBox _previewBox;
        private Label _lblSummary;

        public MainForm()
        {
            Text = "Universal Media & Image Codec Format Inspector";
            Size = new Size(920, 620);
            StartPosition = FormStartPosition.CenterScreen;

            var topPanel = new Panel { Dock = DockStyle.Top, Height = 50, Padding = new Padding(10) };
            _btnRefresh = new Button { Text = "Rescan System Codecs", Width = 160, Dock = DockStyle.Left };
            _btnRefresh.Click += (s, e) => LoadCodecReport();

            _btnTestFile = new Button { Text = "Test Decode Sample File...", Width = 180, Dock = DockStyle.Left };
            _btnTestFile.Click += BtnTestFile_Click;

            _lblSummary = new Label { Dock = DockStyle.Fill, TextAlign = ContentAlignment.MiddleRight, Font = new Font(Font, FontStyle.Bold) };

            topPanel.Controls.Add(_lblSummary);
            topPanel.Controls.Add(_btnTestFile);
            topPanel.Controls.Add(_btnRefresh);

            _grid = new DataGridView
            {
                Dock = DockStyle.Fill,
                ReadOnly = true,
                AllowUserToAddRows = false,
                AutoSizeColumnsMode = DataGridViewAutoSizeColumnsMode.Fill,
                SelectionMode = DataGridViewSelectionMode.FullRowSelect
            };

            _previewBox = new PictureBox
            {
                Dock = DockStyle.Right,
                Width = 260,
                SizeMode = PictureBoxSizeMode.Zoom,
                BorderStyle = BorderStyle.FixedSingle
            };

            Controls.Add(_grid);
            Controls.Add(_previewBox);
            Controls.Add(topPanel);

            LoadCodecReport();
        }

        private void LoadCodecReport()
        {
            var registeredExts = GetRegisteredWicAndMfExtensions();
            var targets = new (string Ext, string Category, string Engine)[]
            {
                (".png (Apple CgBI)", "Image", "CgBIFixer + libvips"),
                (".gif (Animated)", "Image", "libvips / ImageMagick"),
                (".jxl", "Image", "libvips (libjxl)"),
                (".heic", "Image", "libvips (libheif)"),
                (".heif", "Image", "libvips (libheif)"),
                (".avif", "Image", "libvips (libaom/dav1d)"),
                (".webp", "Image", "libvips (libwebp)"),
                (".dng", "RAW Image", "libvips / ImageMagick"),
                (".cr2", "RAW Image", "libvips / ImageMagick"),
                (".nef", "RAW Image", "libvips / ImageMagick"),
                (".arw", "RAW Image", "libvips / ImageMagick"),
                (".psd", "Image", "ImageMagick"),
                (".xcf", "Image", "ImageMagick"),
                (".exr", "HDR Image", "libvips / OpenEXR"),
                (".tga", "Image", "ImageMagick"),
                (".svg", "Vector", "libvips (librsvg)"),
                (".mkv", "Video Container", "FFmpeg ByteStreamHandler"),
                (".webm", "Video Container", "FFmpeg ByteStreamHandler"),
                (".mp4 (HEVC/H.265)", "Video Codec", "Native / FFmpeg MFT"),
                (".mp4 (AV1)", "Video Codec", "Native / FFmpeg MFT"),
                (".mpg (MPEG-2)", "Video Codec", "Native / FFmpeg MFT"),
                (".vp9", "Video Codec", "Native / FFmpeg MFT"),
                (".flac", "Audio", "Native / FFmpeg MFT"),
                (".opus", "Audio", "Native / FFmpeg MFT"),
                (".ogg", "Audio", "FFmpeg ByteStreamHandler"),
                (".alac", "Audio", "Native / FFmpeg MFT"),
                (".ac3", "Audio", "Native / FFmpeg MFT"),
                (".dts", "Audio", "FFmpeg MFT")
            };

            var list = new List<CodecCheckResult>();
            int supportedCount = 0;

            foreach (var t in targets)
            {
                string rawExt = t.Ext.Split(' ')[0].ToLowerInvariant();
                bool isReg = registeredExts.Contains(rawExt) || IsNativeWindowsFormat(rawExt);
                if (isReg) supportedCount++;

                list.Add(new CodecCheckResult
                {
                    Format = t.Ext,
                    Category = t.Category,
                    Status = isReg ? "Supported" : "Not Registered",
                    Provider = isReg ? t.Engine : "Missing Codec"
                });
            }

            _grid.DataSource = list;
            _lblSummary.Text = $"Supported Formats: {supportedCount} / {targets.Length}";
        }

        private HashSet<string> GetRegisteredWicAndMfExtensions()
        {
            var set = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

            // Check WIC Decoder CLSIDs
            using (var clsidRoot = Registry.ClassesRoot.OpenSubKey("CLSID"))
            {
                if (clsidRoot != null)
                {
                    foreach (var subName in clsidRoot.GetSubKeyNames())
                    {
                        using var sub = clsidRoot.OpenSubKey(subName);
                        var exts = sub?.GetValue("FileExtensions") as string;
                        if (!string.IsNullOrEmpty(exts))
                        {
                            foreach (var ext in exts.Split(','))
                            {
                                set.Add(ext.Trim());
                            }
                        }
                    }
                }
            }

            // Check Media Foundation ByteStreamHandlers
            using (var bshRoot = Registry.LocalMachine.OpenSubKey(@"Software\Microsoft\Windows Media Foundation\ByteStreamHandlers"))
            {
                if (bshRoot != null)
                {
                    foreach (var ext in bshRoot.GetSubKeyNames())
                    {
                        set.Add(ext.Trim());
                    }
                }
            }

            return set;
        }

        private bool IsNativeWindowsFormat(string ext)
        {
            string[] inbox = { ".png", ".gif", ".jpg", ".jpeg", ".bmp", ".tiff", ".ico", ".mp4", ".wmv", ".wav", ".mp3" };
            return inbox.Contains(ext);
        }

        private void BtnTestFile_Click(object? sender, EventArgs e)
        {
            using var ofd = new OpenFileDialog { Title = "Select an Image File to Decode via WIC" };
            if (ofd.ShowDialog() == DialogResult.OK)
            {
                try
                {
                    // System.Drawing / WPF BitmapDecoder routes through WIC automatically
                    using var fs = File.OpenRead(ofd.FileName);
                    var bmp = Image.FromStream(fs);
                    _previewBox.Image = bmp;
                    MessageBox.Show($"Successfully decoded {Path.GetFileName(ofd.FileName)} ({bmp.Width}x{bmp.Height}).", "WIC Decode Success");
                }
                catch (Exception ex)
                {
                    MessageBox.Show($"WIC failed to decode file:\n{ex.Message}", "Decode Error", MessageBoxButtons.OK, MessageBoxIcon.Error);
                }
            }
        }
    }
}
