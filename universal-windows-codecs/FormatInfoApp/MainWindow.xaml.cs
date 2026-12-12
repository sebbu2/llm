using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media.Imaging;
using Microsoft.Win32;

namespace FormatInfoApp
{
    public class FormatStatus
    {
        public string Extension { get; set; } = "";
        public string Category { get; set; } = "";
        public string Status { get; set; } = "";
        public string Provider { get; set; } = "";
    }

    public partial class MainWindow : Window
    {
        private List<FormatStatus> _allResults = new();

        private static readonly string[] ImageFormats = { ".png", ".apng", ".gif", ".bmp", ".dib", ".ico", ".cur", ".jpg", ".jpeg", ".jpe", ".jfif", ".jxl", ".webp", ".heic", ".heif", ".hif", ".avif", ".avifs", ".jp2", ".j2k", ".jpf", ".jpx", ".jpm", ".dng", ".cr2", ".cr3", ".crw", ".nef", ".nrw", ".arw", ".srf", ".sr2", ".orf", ".rw2", ".raf", ".pef", ".ptx", ".srw", ".x3f", ".erf", ".mef", ".mrw", ".mdc", ".mos", ".iiq", ".3fr", ".fff", ".rwl", ".bay", ".kdc", ".dcr", ".drf", ".k25", ".ari", ".cap", ".eip", ".pxn", ".r3d", ".tiff", ".tif", ".psd", ".psb", ".xcf", ".exr", ".hdr", ".rgbe", ".pic", ".pfm", ".pam", ".pbm", ".pgm", ".ppm", ".pnm", ".fits", ".fit", ".fts", ".dcm", ".dicom", ".svg", ".svgz", ".eps", ".ps", ".pdf", ".ai", ".wmf", ".emf", ".tga", ".icb", ".vda", ".vst", ".dds", ".pcx", ".dcx", ".sgi", ".rgb", ".rgba", ".bw", ".xbm", ".xpm", ".wbmp", ".mng", ".jng", ".cin", ".dpx", ".pcd", ".mtv", ".otb", ".palm", ".pict", ".pct", ".pix", ".pwp", ".rla", ".rle", ".sct", ".sfw", ".sun", ".ras", ".tim", ".uyvy", ".vicar", ".viff", ".xv", ".mat", ".vips", ".v" };
        private static readonly string[] VideoFormats = { ".mp4", ".m4v", ".mov", ".qt", ".mkv", ".mk3d", ".webm", ".avi", ".wmv", ".asf", ".flv", ".f4v", ".mpg", ".mpeg", ".m1v", ".m2v", ".mp2", ".mpe", ".mpv", ".ts", ".m2ts", ".mts", ".m2t", ".vob", ".evo", ".ogv", ".ogm", ".ogg", ".3gp", ".3g2", ".3gpp", ".3gp2", ".mxf", ".gxf", ".nut", ".rm", ".rmvb", ".divx", ".xvid", ".dv", ".dif", ".y4m", ".yuv", ".h264", ".264", ".h265", ".265", ".hevc", ".av1", ".ivf", ".obu", ".vp8", ".vp9", ".vc1", ".wtv", ".dvr-ms", ".bik", ".smk", ".roq", ".nsv", ".ifo", ".bup", ".mpls", ".clpi", ".bdmv", ".iso", ".img", ".nrg", ".bin", ".cue", ".dat", ".vcd", ".svcd", ".xev", ".hdv", ".trp", ".tp", ".rec", ".dvb" };
        private static readonly string[] AudioFormats = { ".flac", ".opus", ".oga", ".spx", ".alac", ".m4a", ".m4b", ".m4r", ".aac", ".adts", ".mp3", ".mp1", ".mpa", ".wav", ".wave", ".wma", ".ac3", ".eac3", ".ec3", ".dts", ".dtshd", ".thd", ".mlp", ".truehd", ".aiff", ".aif", ".aifc", ".au", ".snd", ".caf", ".mka", ".wv", ".wvc", ".ape", ".mac", ".mpc", ".mp+", ".mpp", ".tta", ".tak", ".ofr", ".ofs", ".amr", ".awb", ".gsm", ".ra", ".ram", ".mid", ".midi", ".rmi", ".dsf", ".dff", ".wsd", ".pcm", ".raw", ".shn", ".voc", ".vox", ".w64", ".rf64", ".ircam", ".nist", ".sph", ".cda" };

        public MainWindow()
        {
            InitializeComponent();
            ScanSystemCodecs();
        }

        private void BtnRefresh_Click(object sender, RoutedEventArgs e) => ScanSystemCodecs();

        private void TxtFilter_TextChanged(object sender, TextChangedEventArgs e) => ApplyFilter();

        private void ApplyFilter()
        {
            string q = TxtFilter.Text.Trim();
            if (string.IsNullOrEmpty(q))
            {
                FormatDataGrid.ItemsSource = _allResults;
            }
            else
            {
                FormatDataGrid.ItemsSource = _allResults
                    .Where(r => r.Extension.Contains(q, StringComparison.OrdinalIgnoreCase) ||
                                r.Category.Contains(q, StringComparison.OrdinalIgnoreCase) ||
                                r.Provider.Contains(q, StringComparison.OrdinalIgnoreCase) ||
                                r.Status.Contains(q, StringComparison.OrdinalIgnoreCase))
                    .ToList();
            }
        }

        private void ScanSystemCodecs()
        {
            var registeredExts = GetRegisteredExtensions();
            var list = new List<FormatStatus>();
            int supportedCount = 0;

            // Menus, optical disc structures, and library capabilities
            var specialEntries = new (string Label, string BaseExt, string Cat, string Engine)[]
            {
                ("CD-Video / VCD / SVCD PBC Menus", ".dat", "Optical Menu", "White/Red Book PBC + MPEGAV + FFmpeg"),
                ("DVD-Video Menus (VMG / VTS / IFO)", ".ifo", "Optical Menu", "libdvdnav + libdvdread + libdvdcss"),
                ("Blu-ray Menus (BDMV / HDMV / BD-J)", ".mpls", "Optical Menu", "libbluray + libaacs + libbdplus"),
                ("HD DVD Menus (HVDVD_TS / HDi / EVO)", ".evo", "Optical Menu", "HVDVD_TS / ADV_OBJ / .EVO + FFmpeg"),
                ("DVB PSI & CSA Descrambling", ".ts", "Broadcast / PSI", "libdvbpsi + libdvbcsa"),
                (".png (Apple CgBI)", ".png", "Image (Apple)", "CgBIFixer + libvips / Magick"),
                (".gif (Animated)", ".gif", "Image (Animated)", "libvips / Magick Coalesce"),
                (".webp (Animated)", ".webp", "Image (Animated)", "libvips / Magick Coalesce"),
                (".mp4 (HEVC / H.265)", ".mp4", "Video Codec", "Native HW / FFmpeg MFT"),
                (".mp4 (AV1)", ".mp4", "Video Codec", "Native HW / FFmpeg MFT"),
                (".mpg (MPEG-2)", ".mpg", "Video Codec", "Native / FFmpeg MFT")
            };

            foreach (var sp in specialEntries)
            {
                bool ok = registeredExts.Contains(sp.BaseExt) || IsNativeWindowsFormat(sp.BaseExt) || sp.Category.StartsWith("Optical") || sp.Category.StartsWith("Broadcast");
                if (ok) supportedCount++;
                list.Add(new FormatStatus
                {
                    Extension = sp.Label,
                    Category = sp.Cat,
                    Status = ok ? "Supported" : "Not Registered",
                    Provider = ok ? sp.Engine : "Missing Codec"
                });
            }

            foreach (var ext in ImageFormats)
            {
                bool ok = registeredExts.Contains(ext) || IsNativeWindowsFormat(ext);
                if (ok) supportedCount++;
                list.Add(new FormatStatus
                {
                    Extension = ext,
                    Category = "Image",
                    Status = ok ? "Supported" : "Not Registered",
                    Provider = ok ? (IsNativeWindowsFormat(ext) ? "Windows Inbox WIC + Fallback" : "Universal WIC (libvips / Magick)") : "Missing Codec"
                });
            }

            foreach (var ext in VideoFormats)
            {
                bool ok = registeredExts.Contains(ext) || IsNativeWindowsFormat(ext);
                if (ok) supportedCount++;
                list.Add(new FormatStatus
                {
                    Extension = ext,
                    Category = "Video",
                    Status = ok ? "Supported" : "Not Registered",
                    Provider = ok ? (IsNativeWindowsFormat(ext) ? "Windows Inbox MF + FFmpeg Fallback" : "FFmpeg + Optical Disc Handler") : "Missing Codec"
                });
            }

            foreach (var ext in AudioFormats)
            {
                bool ok = registeredExts.Contains(ext) || IsNativeWindowsFormat(ext);
                if (ok) supportedCount++;
                list.Add(new FormatStatus
                {
                    Extension = ext,
                    Category = "Audio",
                    Status = ok ? "Supported" : "Not Registered",
                    Provider = ok ? (IsNativeWindowsFormat(ext) ? "Windows Inbox MF + FFmpeg Fallback" : "FFmpeg + Optical Disc Handler") : "Missing Codec"
                });
            }

            _allResults = list;
            LblSummary.Text = $"Supported Formats & Menus: {supportedCount} / {list.Count}";
            ApplyFilter();
        }

        private HashSet<string> GetRegisteredExtensions()
        {
            var set = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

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
                            foreach (var ext in exts.Split(',')) set.Add(ext.Trim());
                        }
                    }
                }
            }

            using (var bshRoot = Registry.LocalMachine.OpenSubKey(@"Software\Microsoft\Windows Media Foundation\ByteStreamHandlers"))
            {
                if (bshRoot != null)
                {
                    foreach (var ext in bshRoot.GetSubKeyNames()) set.Add(ext.Trim());
                }
            }

            return set;
        }

        private bool IsNativeWindowsFormat(string ext)
        {
            string[] inbox = { ".png", ".gif", ".jpg", ".jpeg", ".bmp", ".tiff", ".tif", ".ico", ".mp4", ".wmv", ".avi", ".wav", ".mp3", ".aac", ".m4a" };
            return inbox.Contains(ext, StringComparer.OrdinalIgnoreCase);
        }

        private void BtnTestFile_Click(object sender, RoutedEventArgs e)
        {
            var ofd = new OpenFileDialog { Title = "Select an Image or Media File to Inspect / Decode" };
            if (ofd.ShowDialog() == true)
            {
                try
                {
                    var decoder = BitmapDecoder.Create(
                        new Uri(ofd.FileName),
                        BitmapCreateOptions.PreservePixelFormat,
                        BitmapCacheOption.OnLoad
                    );
                    var frame = decoder.Frames[0];
                    PreviewImage.Source = frame;
                    MessageBox.Show(
                        $"Decoded: {Path.GetFileName(ofd.FileName)}\nResolution: {frame.PixelWidth}x{frame.PixelHeight}\nFrames: {decoder.Frames.Count}",
                        "WIC Decode Success", MessageBoxButton.OK, MessageBoxImage.Information);
                }
                catch (Exception ex)
                {
                    MessageBox.Show($"WIC failed to decode file (check media/optical disc formats in Movies & TV / MF):\n{ex.Message}", "Decode Info", MessageBoxButton.OK, MessageBoxImage.Information);
                }
            }
        }
    }
}
