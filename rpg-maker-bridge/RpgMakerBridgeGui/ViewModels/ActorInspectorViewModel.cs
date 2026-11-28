using System.Collections.ObjectModel;
using System.ComponentModel;
using System.Windows.Data;
using System.Windows.Threading;
using RpgMakerBridgeGui.Models;
using RpgMakerBridgeGui.Services;

namespace RpgMakerBridgeGui.ViewModels;

public sealed class ActorInspectorViewModel : ObservableObject, IDisposable
{
    private readonly IBridgeClient _client;
    private readonly BridgePagedFetcher _fetcher;
    private readonly DispatcherTimer _syncTimer;

    private CancellationTokenSource? _rosterCts;
    private CancellationTokenSource? _detailCts;

    private readonly Dictionary<int, ActorRosterItem> _rosterById = [];
    private ActorRosterItem? _selectedRosterItem;
    private string _filterText = "";
    private bool _partyOnly;
    private bool _isLiveSyncEnabled;
    private bool _useChangeLevelMethod = true;
    private bool _isUserEditing;
    private string _rosterSummary = "0 actors";
    private string _statusText = "Idle";
    private string _lastError = "";

    public ActorInspectorViewModel(IBridgeClient client)
    {
        _client = client;
        _fetcher = new BridgePagedFetcher(client);

        FilteredActors = CollectionViewSource.GetDefaultView(Actors);
        FilteredActors.Filter = FilterActorPredicate;

        RefreshRosterCommand = new AsyncRelayCommand(() => RefreshRosterAsync());
        ReloadSelectedActorCommand = new AsyncRelayCommand(() => ReloadSelectedActorAsync(overwriteDraft: true), () => SelectedRosterItem is not null);
        ApplyEditsCommand = new AsyncRelayCommand(ApplyEditsAsync, () => SelectedRosterItem is not null);
        FullHealCommand = new AsyncRelayCommand(FullHealAsync, () => SelectedRosterItem is not null);
        ClearStatesCommand = new AsyncRelayCommand(ClearStatesAsync, () => SelectedRosterItem is not null);
        AddToPartyCommand = new AsyncRelayCommand(() => RunPartyActionAsync("add"), () => SelectedRosterItem is { InParty: false });
        RemoveFromPartyCommand = new AsyncRelayCommand(() => RunPartyActionAsync("remove"), () => SelectedRosterItem is { InParty: true });
        MovePartyUpCommand = new AsyncRelayCommand(() => MovePartyAsync(-1), () => SelectedRosterItem is { InParty: true, PartyIndex: > 0 });
        MovePartyDownCommand = new AsyncRelayCommand(() => MovePartyAsync(1), () => SelectedRosterItem is { InParty: true });

        _syncTimer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(900) };
        _syncTimer.Tick += async (_, _) =>
        {
            if (!IsLiveSyncEnabled || SelectedRosterItem is null || IsUserEditing)
                return;
            await ReloadSelectedActorAsync(overwriteDraft: true);
        };
    }

    public ObservableCollection<ActorRosterItem> Actors { get; } = [];
    public ICollectionView FilteredActors { get; }
    public ActorDraftViewModel Draft { get; } = new();

    public ActorRosterItem? SelectedRosterItem
    {
        get => _selectedRosterItem;
        set
        {
            if (SetProperty(ref _selectedRosterItem, value))
            {
                IsUserEditing = false;
                if (value is not null)
                    _ = ReloadSelectedActorAsync(overwriteDraft: true);
            }
        }
    }

    public string FilterText
    {
        get => _filterText;
        set
        {
            if (SetProperty(ref _filterText, value))
                FilteredActors.Refresh();
        }
    }

    public bool PartyOnly
    {
        get => _partyOnly;
        set
        {
            if (SetProperty(ref _partyOnly, value))
                FilteredActors.Refresh();
        }
    }

    public bool IsLiveSyncEnabled
    {
        get => _isLiveSyncEnabled;
        set
        {
            if (SetProperty(ref _isLiveSyncEnabled, value))
            {
                if (value) _syncTimer.Start();
                else _syncTimer.Stop();
            }
        }
    }

    public bool UseChangeLevelMethod
    {
        get => _useChangeLevelMethod;
        set => SetProperty(ref _useChangeLevelMethod, value);
    }

    public bool IsUserEditing
    {
        get => _isUserEditing;
        set => SetProperty(ref _isUserEditing, value);
    }

    public string RosterSummary { get => _rosterSummary; set => SetProperty(ref _rosterSummary, value); }
    public string StatusText { get => _statusText; set => SetProperty(ref _statusText, value); }
    public string LastError { get => _lastError; set => SetProperty(ref _lastError, value); }

    public AsyncRelayCommand RefreshRosterCommand { get; }
    public AsyncRelayCommand ReloadSelectedActorCommand { get; }
    public AsyncRelayCommand ApplyEditsCommand { get; }
    public AsyncRelayCommand FullHealCommand { get; }
    public AsyncRelayCommand ClearStatesCommand { get; }
    public AsyncRelayCommand AddToPartyCommand { get; }
    public AsyncRelayCommand RemoveFromPartyCommand { get; }
    public AsyncRelayCommand MovePartyUpCommand { get; }
    public AsyncRelayCommand MovePartyDownCommand { get; }

    private bool FilterActorPredicate(object obj)
    {
        if (obj is not ActorRosterItem item)
            return false;
        if (PartyOnly && !item.InParty)
            return false;
        if (string.IsNullOrWhiteSpace(FilterText))
            return true;

        string q = FilterText.Trim();
        return item.Id.ToString().Contains(q, StringComparison.OrdinalIgnoreCase) ||
               item.Name.Contains(q, StringComparison.OrdinalIgnoreCase);
    }

    public async Task RefreshRosterAsync()
    {
        _rosterCts?.Cancel();
        _rosterCts?.Dispose();
        _rosterCts = new CancellationTokenSource();
        var ct = _rosterCts.Token;

        LastError = "";
        StatusText = "Loading actor roster...";
        var seenIds = new HashSet<int>();
        int totalSlots = 0;

        try
        {
            await _fetcher.FetchAllActorsAsync(page =>
            {
                totalSlots = Math.Max(0, page.Total - 1);
                foreach (var dto in page.Items)
                {
                    seenIds.Add(dto.Id);
                    if (_rosterById.TryGetValue(dto.Id, out var existing))
                    {
                        existing.UpdateFrom(dto);
                    }
                    else
                    {
                        var item = new ActorRosterItem();
                        item.UpdateFrom(dto);
                        _rosterById[dto.Id] = item;
                        Actors.Add(item);
                    }
                }

                RosterSummary = $"{Actors.Count} / {totalSlots} loaded";
                return Task.CompletedTask;
            }, ct);

            for (int i = Actors.Count - 1; i >= 0; i--)
            {
                if (!seenIds.Contains(Actors[i].Id))
                {
                    _rosterById.Remove(Actors[i].Id);
                    Actors.RemoveAt(i);
                }
            }

            FilteredActors.Refresh();
            RosterSummary = $"{Actors.Count} actors ({Actors.Count(a => a.InParty)} in party)";
            StatusText = $"Roster synced ({Actors.Count} actors)";

            if (SelectedRosterItem is null && Actors.Count > 0)
                SelectedRosterItem = Actors.FirstOrDefault(a => a.InParty) ?? Actors[0];
        }
        catch (OperationCanceledException)
        {
        }
        catch (Exception ex)
        {
            LastError = $"Roster sync failed: {ex.Message}";
            StatusText = "Error";
        }
    }

    public async Task ReloadSelectedActorAsync(bool overwriteDraft)
    {
        var target = SelectedRosterItem;
        if (target is null)
            return;

        _detailCts?.Cancel();
        _detailCts?.Dispose();
        _detailCts = new CancellationTokenSource();
        var ct = _detailCts.Token;

        LastError = "";
        int loadedIvars = 0;

        try
        {
            await _fetcher.FetchActorDetailAsync(target.Id, packet =>
            {
                if (packet.Core is { Found: true } core)
                {
                    Draft.ApplyCore(core, overwriteDraft && !IsUserEditing);
                    Draft.CustomIvars.Clear();
                }

                if (packet.Ivars is not null)
                {
                    foreach (var iv in packet.Ivars.Items)
                        Draft.CustomIvars.Add(iv);

                    loadedIvars += packet.Ivars.Items.Count;
                    Draft.IvarProgressText = $"{loadedIvars} / {packet.Ivars.Total}";
                }

                return Task.CompletedTask;
            }, ct);

            StatusText = $"Actor #{target.Id} ({Draft.Name}) synced";
        }
        catch (OperationCanceledException)
        {
        }
        catch (Exception ex)
        {
            LastError = $"Actor #{target.Id} sync failed: {ex.Message}";
        }
    }

    private async Task ApplyEditsAsync()
    {
        if (SelectedRosterItem is null)
            return;

        LastError = "";
        try
        {
            int[] plus = Draft.ParamRows.Select(r => r.PlusValue).ToArray();
            string script = RgssScripts.BuildApplyActorEditsQuery(
                Draft.Id,
                Draft.Name,
                Draft.Nickname,
                Draft.ClassId,
                Draft.Level,
                UseChangeLevelMethod,
                Draft.Hp,
                Draft.Mp,
                Draft.Tp,
                plus);

            await _client.EvalRawAsync(script);
            IsUserEditing = false;
            await ReloadSelectedActorAsync(overwriteDraft: true);
            await RefreshRosterAsync();
            StatusText = $"Applied edits to Actor #{Draft.Id}";
        }
        catch (Exception ex)
        {
            LastError = $"Apply failed: {ex.Message}";
        }
    }

    private async Task FullHealAsync()
    {
        if (SelectedRosterItem is null)
            return;

        LastError = "";
        try
        {
            await _client.EvalRawAsync(RgssScripts.BuildFullHealQuery(SelectedRosterItem.Id));
            IsUserEditing = false;
            await ReloadSelectedActorAsync(overwriteDraft: true);
            await RefreshRosterAsync();
            StatusText = $"Full healed Actor #{SelectedRosterItem.Id}";
        }
        catch (Exception ex)
        {
            LastError = $"Full heal failed: {ex.Message}";
        }
    }

    private async Task ClearStatesAsync()
    {
        if (SelectedRosterItem is null)
            return;

        LastError = "";
        try
        {
            await _client.EvalRawAsync(RgssScripts.BuildClearStatesQuery(SelectedRosterItem.Id));
            await ReloadSelectedActorAsync(overwriteDraft: true);
            StatusText = $"Cleared states for Actor #{SelectedRosterItem.Id}";
        }
        catch (Exception ex)
        {
            LastError = $"Clear states failed: {ex.Message}";
        }
    }

    private async Task RunPartyActionAsync(string action)
    {
        if (SelectedRosterItem is null)
            return;

        LastError = "";
        try
        {
            await _client.EvalRawAsync(RgssScripts.BuildPartyActionQuery(action, SelectedRosterItem.Id));
            await RefreshRosterAsync();
            StatusText = $"Party {action}: Actor #{SelectedRosterItem.Id}";
        }
        catch (Exception ex)
        {
            LastError = $"Party action failed: {ex.Message}";
        }
    }

    private async Task MovePartyAsync(int delta)
    {
        if (SelectedRosterItem is not { InParty: true } item)
            return;

        int fromIdx = item.PartyIndex;
        int toIdx = fromIdx + delta;
        if (toIdx < 0)
            return;

        LastError = "";
        try
        {
            await _client.EvalRawAsync(RgssScripts.BuildPartyActionQuery("move", item.Id, fromIdx, toIdx));
            await RefreshRosterAsync();
            StatusText = $"Moved Actor #{item.Id} to party slot #{toIdx + 1}";
        }
        catch (Exception ex)
        {
            LastError = $"Reorder failed: {ex.Message}";
        }
    }

    public void Dispose()
    {
        _syncTimer.Stop();
        _rosterCts?.Cancel();
        _rosterCts?.Dispose();
        _detailCts?.Cancel();
        _detailCts?.Dispose();
    }
}
