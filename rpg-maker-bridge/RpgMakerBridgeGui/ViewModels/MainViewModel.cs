using RpgMakerBridgeGui.Models;
using RpgMakerBridgeGui.Services;

namespace RpgMakerBridgeGui.ViewModels;

public sealed class MainViewModel : ObservableObject, IDisposable
{
    private readonly IBridgeClient _client;
    private string _pipeName = "RpgMakerBridge";

    public MainViewModel()
    {
        _client = new NamedPipeBridgeClient { PipeName = _pipeName };
        ActorsTab = new ActorInspectorViewModel(_client);
        FlagsTab = new FlagsInspectorViewModel(_client);

        RefreshAllTabsCommand = new AsyncRelayCommand(async () =>
        {
            await ActorsTab.RefreshRosterAsync();
            await FlagsTab.RefreshAllAsync();
        });
    }

    public string PipeName
    {
        get => _pipeName;
        set
        {
            if (SetProperty(ref _pipeName, value))
                _client.PipeName = value;
        }
    }

    public ActorInspectorViewModel ActorsTab { get; }
    public FlagsInspectorViewModel FlagsTab { get; }
    public AsyncRelayCommand RefreshAllTabsCommand { get; }

    public void Dispose()
    {
        ActorsTab.Dispose();
        FlagsTab.Dispose();
    }
}
