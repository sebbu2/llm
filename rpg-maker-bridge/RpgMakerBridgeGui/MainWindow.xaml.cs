using System;
using System.Collections.Generic;
using System.Collections.ObjectModel;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.IO.Pipes;
using System.Linq;
using System.Text;
using System.Text.Json;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;

namespace RpgMakerBridgeGui
{
    public class PipeTarget
    {
        public int Pid { get; set; }
        public string PipeName => $"RpgMakerBridge_{Pid}";
        public string ProcessName { get; set; } = "Unknown";
        public string EngineInfo { get; set; } = "Detecting...";

        public override string ToString() => $"[PID {Pid}] {ProcessName} — {EngineInfo}";
    }

    public class SwitchItem : INotifyPropertyChanged
    {
        private bool _state;
        public int Id { get; set; }
        public bool State
        {
            get => _state;
            set
            {
                _state = value;
                PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(nameof(State)));
                PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(nameof(StateText)));
            }
        }
        public string StateText => State ? "ON (true)" : "OFF (false)";
        public event PropertyChangedEventHandler? PropertyChanged;
    }

    public class VariableItem : INotifyPropertyChanged
    {
        private string _value = "0";
        public int Id { get; set; }
        public string Value
        {
            get => _value;
            set
            {
                _value = value;
                PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(nameof(Value)));
            }
        }
        public event PropertyChangedEventHandler? PropertyChanged;
    }

    public partial class MainWindow : Window
    {
        private PipeTarget? _currentTarget;
        private readonly ObservableCollection<SwitchItem> _switches = new();
        private readonly ObservableCollection<VariableItem> _variables = new();
        private readonly List<string> _commandHistory = new();
        private int _historyIndex = -1;

        public MainWindow()
        {
            InitializeComponent();
            SwitchesGrid.ItemsSource = _switches;
            VariablesGrid.ItemsSource = _variables;
            Loaded += async (_, _) => await ScanActivePipesAsync();
        }

        private async Task<string> SendPipeCommandAsync(string command, int? overridePid = null)
        {
            int? pid = overridePid ?? _currentTarget?.Pid;
            if (pid == null)
                return "{\"error\":\"No active target selected.\"}";

            string pipeName = $"RpgMakerBridge_{pid}";

            return await Task.Run(() =>
            {
                try
                {
                    using var client = new NamedPipeClientStream(".", pipeName, PipeDirection.InOut, PipeOptions.Asynchronous);
                    client.Connect(1500);

                    byte[] reqBytes = Encoding.UTF8.GetBytes(command);
                    client.Write(reqBytes, 0, reqBytes.Length);
                    client.Flush();

                    byte[] buffer = new byte[65536];
                    int bytesRead = client.Read(buffer, 0, buffer.Length);
                    return Encoding.UTF8.GetString(buffer, 0, bytesRead);
                }
                catch (TimeoutException)
                {
                    return "{\"error\":\"Named pipe connection timed out.\"}";
                }
                catch (Exception ex)
                {
                    return $"{{\"error\":\"Pipe I/O error: {ex.Message.Replace("\"", "'")}\"}}";
                }
            });
        }

        private async Task ScanActivePipesAsync()
        {
            StatusFooter.Text = "Scanning \\\\.\\pipe\\ for RpgMakerBridge_* instances...";
            var foundTargets = new List<PipeTarget>();

            string[] pipes = Array.Empty<string>();
            try
            {
                pipes = Directory.GetFiles(@"\\.\pipe\");
            }
            catch
            {
                var candidates = Process.GetProcesses()
                    .Where(p => p.ProcessName.Contains("Game", StringComparison.OrdinalIgnoreCase) ||
                                p.ProcessName.Contains("RPG_RT", StringComparison.OrdinalIgnoreCase) ||
                                p.ProcessName.Contains("Player", StringComparison.OrdinalIgnoreCase));
                pipes = candidates.Select(p => $@"\\.\pipe\RpgMakerBridge_{p.Id}").ToArray();
            }

            foreach (var pipePath in pipes)
            {
                const string prefix = @"\\.\pipe\RpgMakerBridge_";
                if (!pipePath.StartsWith(prefix, StringComparison.OrdinalIgnoreCase))
                    continue;

                if (int.TryParse(pipePath.Substring(prefix.Length), out int pid))
                {
                    string procName = "Exited";
                    try
                    {
                        procName = Process.GetProcessById(pid).ProcessName + ".exe";
                    }
                    catch { continue; }

                    string engineJson = await SendPipeCommandAsync("ENGINE", pid);
                    string engineName = ParseJsonField(engineJson, "engine") ?? "Active Bridge";

                    foundTargets.Add(new PipeTarget
                    {
                        Pid = pid,
                        ProcessName = procName,
                        EngineInfo = engineName
                    });
                }
            }

            PipeComboBox.ItemsSource = foundTargets;
            if (foundTargets.Count > 0)
            {
                PipeComboBox.SelectedIndex = 0;
                StatusFooter.Text = $"Found {foundTargets.Count} active RPG Maker bridge instance(s).";
            }
            else
            {
                _currentTarget = null;
                UpdateConnectionUi(false, "No Bridge Found");
                StatusFooter.Text = "No active RpgMakerBridge pipes detected. Ensure version.dll is beside Game.exe.";
            }
        }

        private void UpdateConnectionUi(bool connected, string text)
        {
            StatusIndicator.Fill = new SolidColorBrush(connected ? Color.FromRgb(34, 197, 94) : Color.FromRgb(239, 68, 68));
            EngineLabel.Text = text;
            EngineLabel.Foreground = new SolidColorBrush(connected ? Color.FromRgb(244, 244, 245) : Color.FromRgb(161, 161, 170));
        }

        private bool IsNwjs => _currentTarget?.EngineInfo.Contains("NW.js", StringComparison.OrdinalIgnoreCase) == true;
        private bool IsRgss => _currentTarget?.EngineInfo.Contains("RGSS", StringComparison.OrdinalIgnoreCase) == true;

        private async Task ExecuteAndLogAsync(string wireCommand)
        {
            AppendLog($"> {wireCommand}");
            string response = await SendPipeCommandAsync(wireCommand);
            AppendLog(FormatOutput(response));
        }

        private async void FetchSwitchesBtn_Click(object sender, RoutedEventArgs e)
        {
            if (_currentTarget == null) return;
            if (!int.TryParse(SwitchStartBox.Text, out int start) || !int.TryParse(SwitchCountBox.Text, out int count))
                return;

            _switches.Clear();
            count = Math.Clamp(count, 1, 200);

            if (IsNwjs)
            {
                string js = $"EVAL JSON.stringify(Array.from({{length:{count}}}, (_,i)=>Boolean($gameSwitches.value({start}+i))))";
                string raw = await SendPipeCommandAsync(js);
                var arr = ExtractJsonArrayFromCdpOrRaw(raw);
                for (int i = 0; i < count; i++)
                {
                    bool val = i < arr.Count && arr[i].Equals("true", StringComparison.OrdinalIgnoreCase);
                    _switches.Add(new SwitchItem { Id = start + i, State = val });
                }
            }
            else if (IsRgss)
            {
                string rb = $"EVAL ({start}...{start + count}).map{{|i| $game_switches[i] ? true : false }}.inspect";
                string raw = await SendPipeCommandAsync(rb);
                var tokens = ParseRubyArrayTokens(raw);
                for (int i = 0; i < count; i++)
                {
                    bool val = i < tokens.Count && tokens[i] == "true";
                    _switches.Add(new SwitchItem { Id = start + i, State = val });
                }
            }
            else
            {
                for (int i = 0; i < count; i++)
                {
                    int id = start + i;
                    string raw = await SendPipeCommandAsync($"SWITCH[{id}]");
                    bool val = raw.Contains("true", StringComparison.OrdinalIgnoreCase);
                    _switches.Add(new SwitchItem { Id = id, State = val });
                }
            }

            StatusFooter.Text = $"Loaded {count} switches starting at #{start}.";
        }

        private async Task SetSwitchStateAsync(SwitchItem item, bool newState)
        {
            item.State = newState;
            string cmd = IsNwjs ? $"EVAL $gameSwitches.setValue({item.Id}, {(newState ? "true" : "false")})"
                       : IsRgss ? $"EVAL $game_switches[{item.Id}] = {(newState ? "true" : "false")}"
                       : $"SWITCH[{item.Id}]={(newState ? 1 : 0)}";

            await ExecuteAndLogAsync(cmd);
        }

        private async void SwitchOn_Click(object sender, RoutedEventArgs e)
        {
            if (((FrameworkElement)sender).DataContext is SwitchItem item)
                await SetSwitchStateAsync(item, true);
        }

        private async void SwitchOff_Click(object sender, RoutedEventArgs e)
        {
            if (((FrameworkElement)sender).DataContext is SwitchItem item)
                await SetSwitchStateAsync(item, false);
        }

        private async void SwitchToggle_Click(object sender, RoutedEventArgs e)
        {
            if (((FrameworkElement)sender).DataContext is SwitchItem item)
                await SetSwitchStateAsync(item, !item.State);
        }

        private async void FetchVarsBtn_Click(object sender, RoutedEventArgs e)
        {
            if (_currentTarget == null) return;
            if (!int.TryParse(VarStartBox.Text, out int start) || !int.TryParse(VarCountBox.Text, out int count))
                return;

            _variables.Clear();
            count = Math.Clamp(count, 1, 200);

            if (IsNwjs)
            {
                string js = $"EVAL JSON.stringify(Array.from({{length:{count}}}, (_,i)=>$gameVariables.value({start}+i)))";
                string raw = await SendPipeCommandAsync(js);
                var arr = ExtractJsonArrayFromCdpOrRaw(raw);
                for (int i = 0; i < count; i++)
                {
                    _variables.Add(new VariableItem { Id = start + i, Value = i < arr.Count ? arr[i] : "0" });
                }
            }
            else if (IsRgss)
            {
                string rb = $"EVAL ({start}...{start + count}).map{{|i| $game_variables[i] }}.inspect";
                string raw = await SendPipeCommandAsync(rb);
                var tokens = ParseRubyArrayTokens(raw);
                for (int i = 0; i < count; i++)
                {
                    _variables.Add(new VariableItem { Id = start + i, Value = i < tokens.Count ? tokens[i] : "0" });
                }
            }
            else
            {
                for (int i = 0; i < count; i++)
                {
                    int id = start + i;
                    string raw = await SendPipeCommandAsync($"VAR[{id}]");
                    string val = ParseJsonField(raw, "value") ?? "0";
                    _variables.Add(new VariableItem { Id = id, Value = val });
                }
            }

            StatusFooter.Text = $"Loaded {count} variables starting at #{start}.";
        }

        private async void WriteVar_Click(object sender, RoutedEventArgs e)
        {
            if (((FrameworkElement)sender).DataContext is not VariableItem item)
                return;

            string cmd = IsNwjs ? $"EVAL $gameVariables.setValue({item.Id}, {item.Value})"
                       : IsRgss ? $"EVAL $game_variables[{item.Id}] = {item.Value}"
                       : $"VAR[{item.Id}]={item.Value}";

            await ExecuteAndLogAsync(cmd);
        }

        private async void ReadSelfSwitch_Click(object sender, RoutedEventArgs e)
        {
            string m = SelfMapIdBox.Text, ev = SelfEventIdBox.Text;
            string k = (SelfKeyBox.SelectedItem as ComboBoxItem)?.Content?.ToString() ?? "A";

            string cmd = IsNwjs ? $"EVAL $gameSelfSwitches.value([{m}, {ev}, '{k}'])"
                       : $"EVAL $game_self_switches[[{m}, {ev}, '{k}']]";
            await ExecuteAndLogAsync(cmd);
        }

        private async void SetSelfSwitchOn_Click(object sender, RoutedEventArgs e) => await SetSelfSwitchAsync(true);
        private async void SetSelfSwitchOff_Click(object sender, RoutedEventArgs e) => await SetSelfSwitchAsync(false);

        private async Task SetSelfSwitchAsync(bool state)
        {
            string m = SelfMapIdBox.Text, ev = SelfEventIdBox.Text;
            string k = (SelfKeyBox.SelectedItem as ComboBoxItem)?.Content?.ToString() ?? "A";
            string val = state ? "true" : "false";

            string cmd = IsNwjs ? $"EVAL $gameSelfSwitches.setValue([{m}, {ev}, '{k}'], {val})"
                       : $"EVAL $game_self_switches[[{m}, {ev}, '{k}']] = {val}";
            await ExecuteAndLogAsync(cmd);
        }

        private async void AddGold_Click(object sender, RoutedEventArgs e)
        {
            string cmd = IsNwjs ? "EVAL $gameParty.gainGold(10000)"
                       : IsRgss ? "EVAL $game_party.gain_gold(10000)"
                       : "INSPECT GOLD";
            await ExecuteAndLogAsync(cmd);
        }

        private async void HealParty_Click(object sender, RoutedEventArgs e)
        {
            string cmd = IsNwjs ? "EVAL $gameParty.members().forEach(a => a.recoverAll())"
                       : "EVAL $game_party.members.each(&:recover_all)";
            await ExecuteAndLogAsync(cmd);
        }

        private async void InspectPlayer_Click(object sender, RoutedEventArgs e)
        {
            string cmd = IsNwjs ? "INSPECT ({ mapId: $gameMap.mapId(), x: $gamePlayer.x, y: $gamePlayer.y })"
                       : "EVAL [$game_map.map_id, $game_player.x, $game_player.y]";
            await ExecuteAndLogAsync(cmd);
        }

        private async void InspectGold_Click(object sender, RoutedEventArgs e)
        {
            string cmd = IsNwjs ? "EVAL $gameParty.gold()"
                       : IsRgss ? "EVAL $game_party.gold"
                       : "INSPECT GOLD";
            await ExecuteAndLogAsync(cmd);
        }

        private async void InspectActor1_Click(object sender, RoutedEventArgs e)
        {
            string cmd = IsNwjs ? "INSPECT $gameActors.actor(1)"
                       : "EVAL $game_actors[1]";
            await ExecuteAndLogAsync(cmd);
        }

        private async void InspectDb_Click(object sender, RoutedEventArgs e)
        {
            string category = (DbTypeBox.SelectedItem as ComboBoxItem)?.Content?.ToString() ?? "Items";
            string id = DbIdBox.Text;

            string cmd = IsNwjs
                ? $"INSPECT $data{category}[{id}]"
                : $"EVAL $data_{category.ToLowerInvariant()}[{id}]";

            await ExecuteAndLogAsync(cmd);
        }

        private async void ExecuteCommand_Click(object sender, RoutedEventArgs e)
        {
            string text = CommandInput.Text.Trim();
            if (string.IsNullOrEmpty(text)) return;

            _commandHistory.Add(text);
            _historyIndex = _commandHistory.Count;
            CommandInput.Clear();

            string mode = (CommandModeBox.SelectedItem as ComboBoxItem)?.Content?.ToString() ?? "EVAL";
            string wire = mode == "RAW" ? text : $"{mode} {text}";

            await ExecuteAndLogAsync(wire);
        }

        private void CommandInput_PreviewKeyDown(object sender, KeyEventArgs e)
        {
            if (e.Key == Key.Enter)
            {
                ExecuteCommand_Click(sender, e);
                e.Handled = true;
            }
            else if (e.Key == Key.Up && _commandHistory.Count > 0)
            {
                _historyIndex = Math.Max(0, _historyIndex - 1);
                CommandInput.Text = _commandHistory[_historyIndex];
                CommandInput.CaretIndex = CommandInput.Text.Length;
                e.Handled = true;
            }
            else if (e.Key == Key.Down && _commandHistory.Count > 0)
            {
                _historyIndex = Math.Min(_commandHistory.Count, _historyIndex + 1);
                CommandInput.Text = _historyIndex < _commandHistory.Count ? _commandHistory[_historyIndex] : "";
                CommandInput.CaretIndex = CommandInput.Text.Length;
                e.Handled = true;
            }
        }

        private async void RefreshPipesBtn_Click(object sender, RoutedEventArgs e) => await ScanActivePipesAsync();

        private async void ConnectManualPidBtn_Click(object sender, RoutedEventArgs e)
        {
            if (!int.TryParse(ManualPidBox.Text.Trim(), out int pid)) return;
            string engineJson = await SendPipeCommandAsync("ENGINE", pid);
            string engineName = ParseJsonField(engineJson, "engine") ?? "Connected";

            _currentTarget = new PipeTarget { Pid = pid, ProcessName = $"PID_{pid}", EngineInfo = engineName };
            UpdateConnectionUi(true, $"{engineName} (PID {pid})");
            AppendLog($"[Connected manually to \\\\.\\pipe\\RpgMakerBridge_{pid}]");
        }

        private void PipeComboBox_SelectionChanged(object sender, SelectionChangedEventArgs e)
        {
            if (PipeComboBox.SelectedItem is PipeTarget target)
            {
                _currentTarget = target;
                UpdateConnectionUi(true, $"{target.EngineInfo} (PID {target.Pid})");
                AppendLog($"[Attached to {target}]");
            }
        }

        private void ClearConsole_Click(object sender, RoutedEventArgs e) => ConsoleOutput.Clear();

        private void AppendLog(string line)
        {
            ConsoleOutput.AppendText(line + Environment.NewLine);
            ConsoleOutput.ScrollToEnd();
        }

        private string FormatOutput(string raw)
        {
            if (PrettyJsonCheck.IsChecked != true) return raw;
            try
            {
                using var doc = JsonDocument.Parse(raw);
                return JsonSerializer.Serialize(doc.RootElement, new JsonSerializerOptions { WriteIndented = true });
            }
            catch
            {
                return raw;
            }
        }

        private static string? ParseJsonField(string json, string fieldName)
        {
            try
            {
                using var doc = JsonDocument.Parse(json);
                if (doc.RootElement.TryGetProperty(fieldName, out var prop))
                    return prop.ToString();
            }
            catch { }
            return null;
        }

        private static List<string> ExtractJsonArrayFromCdpOrRaw(string raw)
        {
            var list = new List<string>();
            try
            {
                using var doc = JsonDocument.Parse(raw);
                string? inner = null;
                if (doc.RootElement.TryGetProperty("result", out var res1) &&
                    res1.TryGetProperty("result", out var res2) &&
                    res2.TryGetProperty("value", out var valProp))
                {
                    inner = valProp.GetString();
                }

                if (!string.IsNullOrEmpty(inner))
                {
                    using var innerDoc = JsonDocument.Parse(inner);
                    if (innerDoc.RootElement.ValueKind == JsonValueKind.Array)
                    {
                        foreach (var el in innerDoc.RootElement.EnumerateArray())
                            list.Add(el.ToString());
                    }
                }
            }
            catch { }
            return list;
        }

        private static List<string> ParseRubyArrayTokens(string raw)
        {
            int start = raw.IndexOf('[');
            int end = raw.LastIndexOf(']');
            if (start < 0 || end <= start) return new List<string>();

            string body = raw.Substring(start + 1, end - start - 1);
            return body.Split(',')
                       .Select(s => s.Trim())
                       .Select(s => s == "nil" ? "0" : s)
                       .ToList();
        }
    }
}
