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
        private string _name = "";
        public int Id { get; set; }
        public string Name
        {
            get => _name;
            set { _name = value; PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(nameof(Name))); }
        }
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
        private string _name = "";
        public int Id { get; set; }
        public string Name
        {
            get => _name;
            set { _name = value; PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(nameof(Name))); }
        }
        public string Value
        {
            get => _value;
            set { _value = value; PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(nameof(Value))); }
        }
        public event PropertyChangedEventHandler? PropertyChanged;
    }

    public class SelfSwitchEntry : INotifyPropertyChanged
    {
        private bool _state;
        public string MapId { get; set; } = "";
        public string EventId { get; set; } = "";
        public string Key { get; set; } = "A";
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

    public partial class MainWindow : Window
    {
        private PipeTarget? _currentTarget;
        private readonly ObservableCollection<SwitchItem> _switches = new();
        private readonly ObservableCollection<VariableItem> _variables = new();
        private readonly ObservableCollection<SelfSwitchEntry> _selfSwitches = new();
        private readonly List<string> _commandHistory = new();
        private int _historyIndex = -1;

        public MainWindow()
        {
            InitializeComponent();
            SwitchesGrid.ItemsSource = _switches;
            VariablesGrid.ItemsSource = _variables;
            SelfSwitchesGrid.ItemsSource = _selfSwitches;
            Loaded += async (_, _) => await ScanActivePipesAsync();
        }

        private async Task<string> SendPipeCommandAsync(string command, int? overridePid = null, int connectTimeoutMs = 1500)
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
                    client.Connect(connectTimeoutMs);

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
            StatusFooter.Text = "Scanning active RpgMakerBridge pipes...";
            var foundTargets = new List<PipeTarget>();
            int selfPid = Environment.ProcessId;

            var candidatePids = new HashSet<int>();
            try
            {
                foreach (var p in Directory.GetFiles(@"\\.\pipe\"))
                {
                    const string prefix = @"\\.\pipe\RpgMakerBridge_";
                    if (p.StartsWith(prefix, StringComparison.OrdinalIgnoreCase) &&
                        int.TryParse(p.Substring(prefix.Length), out int pid) &&
                        pid != selfPid)
                    {
                        candidatePids.Add(pid);
                    }
                }
            }
            catch { }

            if (candidatePids.Count == 0)
            {
                foreach (var proc in Process.GetProcesses())
                {
                    if (proc.Id != selfPid)
                        candidatePids.Add(proc.Id);
                }
            }

            int timeoutMs = candidatePids.Count > 50 ? 25 : 100;

            var tasks = candidatePids.Select(async pid =>
            {
                string procName = "Game.exe";
                try { procName = Process.GetProcessById(pid).ProcessName + ".exe"; }
                catch { return null; }

                string engineJson = await SendPipeCommandAsync("ENGINE", pid, connectTimeoutMs: timeoutMs);
                string? engineName = ParseJsonField(engineJson, "engine");
                if (!string.IsNullOrEmpty(engineName))
                {
                    return new PipeTarget
                    {
                        Pid = pid,
                        ProcessName = procName,
                        EngineInfo = engineName
                    };
                }
                return null;
            });

            var results = await Task.WhenAll(tasks);
            foreach (var r in results)
            {
                if (r != null) foundTargets.Add(r);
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
                StatusFooter.Text = "No active RpgMakerBridge pipes detected. Ensure version.dll is beside Game.exe or use Connect PID.";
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

        private async Task RefreshSwitchCountsAsync()
        {
            if (_currentTarget == null) return;
            if (IsNwjs)
            {
                string raw = await SendPipeCommandAsync("EVAL JSON.stringify($dataSystem && $dataSystem.switches ? $dataSystem.switches.length - 1 : 0)");
                string? val = ExtractUnwrappedValue(raw);
                if (int.TryParse(val, out int total))
                    SwitchCountLabel.Text = $"Total Switches in Database ($dataSystem.switches): {total}";
            }
            else if (IsRgss)
            {
                string raw = await SendPipeCommandAsync("EVAL ($data_system && $data_system.switches ? $data_system.switches.size - 1 : 0)");
                string? val = ExtractUnwrappedValue(raw);
                if (int.TryParse(val, out int total))
                    SwitchCountLabel.Text = $"Total Switches in Database ($data_system.switches): {total}";
            }
        }

        private async Task RefreshVariableCountsAsync()
        {
            if (_currentTarget == null) return;
            if (IsNwjs)
            {
                string raw = await SendPipeCommandAsync("EVAL JSON.stringify($dataSystem && $dataSystem.variables ? $dataSystem.variables.length - 1 : 0)");
                string? val = ExtractUnwrappedValue(raw);
                if (int.TryParse(val, out int total))
                    VarCountLabel.Text = $"Total Variables in Database ($dataSystem.variables): {total}";
            }
            else if (IsRgss)
            {
                string raw = await SendPipeCommandAsync("EVAL ($data_system && $data_system.variables ? $data_system.variables.size - 1 : 0)");
                string? val = ExtractUnwrappedValue(raw);
                if (int.TryParse(val, out int total))
                    VarCountLabel.Text = $"Total Variables in Database ($data_system.variables): {total}";
            }
        }

        private async void FetchAllSwitchesBtn_Click(object sender, RoutedEventArgs e)
        {
            SwitchStartBox.Text = "1";
            SwitchCountBox.Text = "200";
            await LoadSwitchesAsync(1, 200);
        }

        private async void FetchSwitchesBtn_Click(object sender, RoutedEventArgs e)
        {
            if (!int.TryParse(SwitchStartBox.Text, out int start) || !int.TryParse(SwitchCountBox.Text, out int count))
                return;
            await LoadSwitchesAsync(Math.Max(1, start), Math.Clamp(count, 1, 200));
        }

        private async Task LoadSwitchesAsync(int start, int count)
        {
            if (_currentTarget == null) return;
            _switches.Clear();
            await RefreshSwitchCountsAsync();

            if (IsNwjs)
            {
                string js = "EVAL JSON.stringify(Array.from({length:" + count + "}, (_,i)=>{ const id=" + start + "+i; return { id, name: ($dataSystem && $dataSystem.switches && $dataSystem.switches[id]) || '', value: Boolean($gameSwitches && $gameSwitches.value(id)) }; }))";
                string raw = await SendPipeCommandAsync(js);
                var items = ParseJsonElementListFromResponse(raw);
                foreach (var el in items)
                {
                    int id = el.TryGetProperty("id", out var pId) ? pId.GetInt32() : start;
                    string name = el.TryGetProperty("name", out var pName) ? (pName.GetString() ?? "") : "";
                    bool val = el.TryGetProperty("value", out var pVal) && pVal.ValueKind == JsonValueKind.True;
                    _switches.Add(new SwitchItem { Id = id, Name = name, State = val });
                }
            }
            else if (IsRgss)
            {
                for (int i = 0; i < count; i++)
                {
                    int id = start + i;
                    string sRaw = await SendPipeCommandAsync($"EVAL ($game_switches ? !!$game_switches[{id}] : false)");
                    bool val = (ExtractUnwrappedValue(sRaw) ?? "").Trim() == "true";
                    string nRaw = await SendPipeCommandAsync($"EVAL (($data_system && $data_system.switches && $data_system.switches[{id}]) || '').to_s");
                    string name = (ExtractUnwrappedValue(nRaw) ?? "").Trim().Trim('"');
                    _switches.Add(new SwitchItem { Id = id, Name = name, State = val });
                }
            }
            else
            {
                for (int i = 0; i < count; i++)
                {
                    int id = start + i;
                    string raw = await SendPipeCommandAsync($"SWITCH[{id}]");
                    bool val = raw.Contains("true", StringComparison.OrdinalIgnoreCase);
                    _switches.Add(new SwitchItem { Id = id, Name = "", State = val });
                }
            }

            StatusFooter.Text = $"Loaded {_switches.Count} switches starting at #{start}.";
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

        private async void FetchAllVarsBtn_Click(object sender, RoutedEventArgs e)
        {
            VarStartBox.Text = "1";
            VarCountBox.Text = "200";
            await LoadVariablesAsync(1, 200);
        }

        private async void FetchVarsBtn_Click(object sender, RoutedEventArgs e)
        {
            if (!int.TryParse(VarStartBox.Text, out int start) || !int.TryParse(VarCountBox.Text, out int count))
                return;
            await LoadVariablesAsync(Math.Max(1, start), Math.Clamp(count, 1, 200));
        }

        private async Task LoadVariablesAsync(int start, int count)
        {
            if (_currentTarget == null) return;
            _variables.Clear();
            await RefreshVariableCountsAsync();

            if (IsNwjs)
            {
                string js = "EVAL JSON.stringify(Array.from({length:" + count + "}, (_,i)=>{ const id=" + start + "+i; const v = ($gameVariables && $gameVariables.value(id)); return { id, name: ($dataSystem && $dataSystem.variables && $dataSystem.variables[id]) || '', value: v === undefined || v === null ? 0 : v }; }))";
                string raw = await SendPipeCommandAsync(js);
                var items = ParseJsonElementListFromResponse(raw);
                foreach (var el in items)
                {
                    int id = el.TryGetProperty("id", out var pId) ? pId.GetInt32() : start;
                    string name = el.TryGetProperty("name", out var pName) ? (pName.GetString() ?? "") : "";
                    string valStr = el.TryGetProperty("value", out var pVal) ? pVal.ToString() : "0";
                    _variables.Add(new VariableItem { Id = id, Name = name, Value = valStr });
                }
            }
            else if (IsRgss)
            {
                for (int i = 0; i < count; i++)
                {
                    int id = start + i;
                    string vRaw = await SendPipeCommandAsync($"EVAL ($game_variables ? ($game_variables[{id}] || 0) : 0)");
                    string valStr = ExtractUnwrappedValue(vRaw) ?? "0";
                    string nRaw = await SendPipeCommandAsync($"EVAL (($data_system && $data_system.variables && $data_system.variables[{id}]) || '').to_s");
                    string name = (ExtractUnwrappedValue(nRaw) ?? "").Trim().Trim('"');
                    _variables.Add(new VariableItem { Id = id, Name = name, Value = valStr });
                }
            }
            else
            {
                for (int i = 0; i < count; i++)
                {
                    int id = start + i;
                    string raw = await SendPipeCommandAsync($"VAR[{id}]");
                    string val = ParseJsonField(raw, "value") ?? "0";
                    _variables.Add(new VariableItem { Id = id, Name = "", Value = val });
                }
            }

            StatusFooter.Text = $"Loaded {_variables.Count} variables starting at #{start}.";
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

        private async void ListSelfSwitches_Click(object sender, RoutedEventArgs e)
        {
            if (_currentTarget == null) return;
            _selfSwitches.Clear();

            if (IsNwjs)
            {
                string js = "EVAL JSON.stringify(Object.entries(($gameSelfSwitches && $gameSelfSwitches._data) || {}).map(([k, v]) => { const parts = k.split(','); return { mapId: parts[0] || '', eventId: parts[1] || '', key: parts[2] || '', value: Boolean(v) }; }))";
                string raw = await SendPipeCommandAsync(js);
                var items = ParseJsonElementListFromResponse(raw);
                foreach (var el in items)
                {
                    _selfSwitches.Add(new SelfSwitchEntry
                    {
                        MapId = el.TryGetProperty("mapId", out var pM) ? pM.ToString() : "",
                        EventId = el.TryGetProperty("eventId", out var pE) ? pE.ToString() : "",
                        Key = el.TryGetProperty("key", out var pK) ? (pK.GetString() ?? "") : "",
                        State = el.TryGetProperty("value", out var pV) && pV.ValueKind == JsonValueKind.True
                    });
                }
                StatusFooter.Text = $"Listed {_selfSwitches.Count} active self-switches.";
            }
            else if (IsRgss)
            {
                string rb = "EVAL ($game_self_switches ? $game_self_switches.instance_variable_get(:@data) : {})";
                await ExecuteAndLogAsync(rb);
            }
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
            await ApplySelfSwitchValueAsync(m, ev, k, state);
        }

        private async void RowSelfSwitchOn_Click(object sender, RoutedEventArgs e)
        {
            if (((FrameworkElement)sender).DataContext is SelfSwitchEntry entry)
            {
                entry.State = true;
                await ApplySelfSwitchValueAsync(entry.MapId, entry.EventId, entry.Key, true);
            }
        }

        private async void RowSelfSwitchOff_Click(object sender, RoutedEventArgs e)
        {
            if (((FrameworkElement)sender).DataContext is SelfSwitchEntry entry)
            {
                entry.State = false;
                await ApplySelfSwitchValueAsync(entry.MapId, entry.EventId, entry.Key, false);
            }
        }

        private async Task ApplySelfSwitchValueAsync(string m, string ev, string k, bool state)
        {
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

        private static string? ExtractUnwrappedValue(string raw)
        {
            try
            {
                using var doc = JsonDocument.Parse(raw);
                if (doc.RootElement.TryGetProperty("result", out var res1))
                {
                    if (res1.ValueKind == JsonValueKind.Object &&
                        res1.TryGetProperty("result", out var res2) &&
                        res2.TryGetProperty("value", out var valProp))
                    {
                        return valProp.ToString();
                    }
                    return res1.ToString();
                }
            }
            catch { }
            return null;
        }

        private static List<JsonElement> ParseJsonElementListFromResponse(string raw)
        {
            var result = new List<JsonElement>();
            string? inner = ExtractUnwrappedValue(raw);
            if (string.IsNullOrEmpty(inner)) return result;
            try
            {
                using var doc = JsonDocument.Parse(inner);
                if (doc.RootElement.ValueKind == JsonValueKind.Array)
                {
                    foreach (var el in doc.RootElement.EnumerateArray())
                        result.Add(el.Clone());
                }
            }
            catch { }
            return result;
        }
    }
}
