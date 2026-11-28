using System.Collections.ObjectModel;
using System.ComponentModel;
using System.Text.Json;
using System.Windows.Data;
using RpgMakerBridgeGui.Models;
using RpgMakerBridgeGui.Services;

namespace RpgMakerBridgeGui.ViewModels;

public sealed class FlagsInspectorViewModel : ObservableObject, IDisposable
{
    private readonly IBridgeClient _client;
    private readonly BridgePagedFetcher _fetcher;
    private CancellationTokenSource? _fetchCts;

    private string _filterText = "";
    private bool _hideUnnamed;
    private bool _onlyActiveOrNonZero;
    private string _statusText = "Idle";
    private string _countsSummary = "Switches: 0 | Variables: 0 | Self-Switches: 0";
    private string _lastError = "";

    private int _newSswMapId = 1;
    private int _newSswEventId = 1;
    private string _newSswKey = "A";
    private bool _newSswValue = true;

    public FlagsInspectorViewModel(IBridgeClient client)
    {
        _client = client;
        _fetcher = new BridgePagedFetcher(client);

        FilteredSwitches = CollectionViewSource.GetDefaultView(Switches);
        FilteredSwitches.Filter = FilterSwitch;

        FilteredVariables = CollectionViewSource.GetDefaultView(Variables);
        FilteredVariables.Filter = FilterVariable;

        FilteredSelfSwitches = CollectionViewSource.GetDefaultView(SelfSwitches);
        FilteredSelfSwitches.Filter = FilterSelfSwitch;

        RefreshAllCommand = new AsyncRelayCommand(RefreshAllAsync);
        ToggleSwitchCommand = new AsyncRelayCommand(p => p is SwitchRowViewModel row ? SetSwitchAsync(row) : Task.CompletedTask);
        CommitVariableCommand = new AsyncRelayCommand(p => p is VariableRowViewModel row ? SetVariableAsync(row) : Task.CompletedTask);
        ToggleSelfSwitchCommand = new AsyncRelayCommand(p => p is SelfSwitchRowViewModel row ? SetSelfSwitchAsync(row) : Task.CompletedTask);
        AddOrSetSelfSwitchCommand = new AsyncRelayCommand(AddOrSetSelfSwitchAsync);
    }

    public ObservableCollection<SwitchRowViewModel> Switches { get; } = [];
    public ObservableCollection<VariableRowViewModel> Variables { get; } = [];
    public ObservableCollection<SelfSwitchRowViewModel> SelfSwitches { get; } = [];

    public ICollectionView FilteredSwitches { get; }
    public ICollectionView FilteredVariables { get; }
    public ICollectionView FilteredSelfSwitches { get; }

    public string FilterText
    {
        get => _filterText;
        set
        {
            if (SetProperty(ref _filterText, value))
                RefreshFilters();
        }
    }

    public bool HideUnnamed
    {
        get => _hideUnnamed;
        set
        {
            if (SetProperty(ref _hideUnnamed, value))
                RefreshFilters();
        }
    }

    public bool OnlyActiveOrNonZero
    {
        get => _onlyActiveOrNonZero;
        set
        {
            if (SetProperty(ref _onlyActiveOrNonZero, value))
                RefreshFilters();
        }
    }

    public string StatusText { get => _statusText; set => SetProperty(ref _statusText, value); }
    public string CountsSummary { get => _countsSummary; set => SetProperty(ref _countsSummary, value); }
    public string LastError { get => _lastError; set => SetProperty(ref _lastError, value); }

    public int NewSswMapId { get => _newSswMapId; set => SetProperty(ref _newSswMapId, value); }
    public int NewSswEventId { get => _newSswEventId; set => SetProperty(ref _newSswEventId, value); }
    public string NewSswKey { get => _newSswKey; set => SetProperty(ref _newSswKey, value); }
    public bool NewSswValue { get => _newSswValue; set => SetProperty(ref _newSswValue, value); }

    public AsyncRelayCommand RefreshAllCommand { get; }
    public AsyncRelayCommand ToggleSwitchCommand { get; }
    public AsyncRelayCommand CommitVariableCommand { get; }
    public AsyncRelayCommand ToggleSelfSwitchCommand { get; }
    public AsyncRelayCommand AddOrSetSelfSwitchCommand { get; }

    private void RefreshFilters()
    {
        FilteredSwitches.Refresh();
        FilteredVariables.Refresh();
        FilteredSelfSwitches.Refresh();
    }

    private bool FilterSwitch(object obj)
    {
        if (obj is not SwitchRowViewModel row)
            return false;
        if (HideUnnamed && string.IsNullOrWhiteSpace(row.Name))
            return false;
        if (OnlyActiveOrNonZero && !row.Value)
            return false;
        if (string.IsNullOrWhiteSpace(FilterText))
            return true;

        string q = FilterText.Trim();
        return row.Id.ToString().Contains(q, StringComparison.OrdinalIgnoreCase) ||
               row.Name.Contains(q, StringComparison.OrdinalIgnoreCase);
    }

    private bool FilterVariable(object obj)
    {
        if (obj is not VariableRowViewModel row)
            return false;
        if (HideUnnamed && string.IsNullOrWhiteSpace(row.Name))
            return false;
        if (OnlyActiveOrNonZero && (row.RawValue == "0" || string.IsNullOrWhiteSpace(row.RawValue)))
            return false;
        if (string.IsNullOrWhiteSpace(FilterText))
            return true;

        string q = FilterText.Trim();
        return row.Id.ToString().Contains(q, StringComparison.OrdinalIgnoreCase) ||
               row.Name.Contains(q, StringComparison.OrdinalIgnoreCase) ||
               row.RawValue.Contains(q, StringComparison.OrdinalIgnoreCase);
    }

    private bool FilterSelfSwitch(object obj)
    {
        if (obj is not SelfSwitchRowViewModel row)
            return false;
        if (OnlyActiveOrNonZero && !row.Value)
            return false;
        if (string.IsNullOrWhiteSpace(FilterText))
            return true;

        string q = FilterText.Trim();
        return row.CompositeKey.Contains(q, StringComparison.OrdinalIgnoreCase);
    }

    public async Task RefreshAllAsync()
    {
        _fetchCts?.Cancel();
        _fetchCts?.Dispose();
        _fetchCts = new CancellationTokenSource();
        var ct = _fetchCts.Token;

        LastError = "";
        StatusText = "Streaming bundled switches, variables & self-switches...";
        Switches.Clear();
        Variables.Clear();
        SelfSwitches.Clear();

        int packetCount = 0;

        try
        {
            await _fetcher.FetchAllFlagsAsync(packet =>
            {
                packetCount++;

                foreach (var tuple in packet.Switches)
                {
                    if (tuple.Length < 3) continue;
                    Switches.Add(new SwitchRowViewModel
                    {
                        Id = tuple[0].GetInt32(),
                        Name = tuple[1].GetString() ?? "",
                        Value = tuple[2].ValueKind == JsonValueKind.True
                    });
                }

                foreach (var tuple in packet.Variables)
                {
                    if (tuple.Length < 3) continue;
                    string rawVal = tuple[2].ValueKind switch
                    {
                        JsonValueKind.Null => "nil",
                        JsonValueKind.True => "true",
                        JsonValueKind.False => "false",
                        JsonValueKind.String => tuple[2].GetString() ?? "",
                        _ => tuple[2].GetRawText()
                    };
                    Variables.Add(new VariableRowViewModel
                    {
                        Id = tuple[0].GetInt32(),
                        Name = tuple[1].GetString() ?? "",
                        RawValue = rawVal
                    });
                }

                foreach (var tuple in packet.SelfSwitches)
                {
                    if (tuple.Length < 4) continue;
                    SelfSwitches.Add(new SelfSwitchRowViewModel
                    {
                        MapId = tuple[0].GetInt32(),
                        EventId = tuple[1].GetInt32(),
                        Key = tuple[2].GetString() ?? "A",
                        Value = tuple[3].ValueKind == JsonValueKind.True
                    });
                }

                int totSw = packet.Totals.Length > 0 ? packet.Totals[0] : Switches.Count;
                int totVar = packet.Totals.Length > 1 ? packet.Totals[1] : Variables.Count;
                int totSsw = packet.Totals.Length > 2 ? packet.Totals[2] : SelfSwitches.Count;

                CountsSummary = $"Switches: {Switches.Count}/{totSw} | Variables: {Variables.Count}/{totVar} | Self-Switches: {SelfSwitches.Count}/{totSsw}";
                return Task.CompletedTask;
            }, ct);

            RefreshFilters();
            StatusText = $"Synced in {packetCount} packet(s)";
        }
        catch (OperationCanceledException)
        {
        }
        catch (Exception ex)
        {
            LastError = $"Flags sync failed: {ex.Message}";
            StatusText = "Error";
        }
    }

    public async Task SetSwitchAsync(SwitchRowViewModel row)
    {
        LastError = "";
        try
        {
            await _client.EvalRawAsync(RgssScripts.BuildSetSwitchQuery(row.Id, row.Value));
            StatusText = $"Switch #{row.Id} = {row.Value}";
        }
        catch (Exception ex)
        {
            LastError = $"Switch #{row.Id} update failed: {ex.Message}";
        }
    }

    public async Task SetVariableAsync(VariableRowViewModel row)
    {
        LastError = "";
        try
        {
            await _client.EvalRawAsync(RgssScripts.BuildSetVariableQuery(row.Id, row.RawValue));
            StatusText = $"Variable #{row.Id} = {row.RawValue}";
        }
        catch (Exception ex)
        {
            LastError = $"Variable #{row.Id} update failed: {ex.Message}";
        }
    }

    public async Task SetSelfSwitchAsync(SelfSwitchRowViewModel row)
    {
        LastError = "";
        try
        {
            await _client.EvalRawAsync(RgssScripts.BuildSetSelfSwitchQuery(row.MapId, row.EventId, row.Key, row.Value));
            StatusText = $"SelfSwitch {row.CompositeKey} = {row.Value}";
        }
        catch (Exception ex)
        {
            LastError = $"SelfSwitch {row.CompositeKey} update failed: {ex.Message}";
        }
    }

    private async Task AddOrSetSelfSwitchAsync()
    {
        string key = string.IsNullOrWhiteSpace(NewSswKey) ? "A" : NewSswKey.Trim();
        var existing = SelfSwitches.FirstOrDefault(s =>
            s.MapId == NewSswMapId && s.EventId == NewSswEventId && s.Key.Equals(key, StringComparison.OrdinalIgnoreCase));

        if (existing is null)
        {
            existing = new SelfSwitchRowViewModel
            {
                MapId = NewSswMapId,
                EventId = NewSswEventId,
                Key = key,
                Value = NewSswValue
            };
            SelfSwitches.Add(existing);
        }
        else
        {
            existing.Value = NewSswValue;
        }

        await SetSelfSwitchAsync(existing);
        FilteredSelfSwitches.Refresh();
    }

    public void Dispose()
    {
        _fetchCts?.Cancel();
        _fetchCts?.Dispose();
    }
}
