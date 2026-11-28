using System.Collections.ObjectModel;
using System.ComponentModel;
using System.Runtime.CompilerServices;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace RpgMakerBridgeGui.Models;

public abstract class ObservableObject : INotifyPropertyChanged
{
    public event PropertyChangedEventHandler? PropertyChanged;

    protected bool SetProperty<T>(ref T field, T value, [CallerMemberName] string? propertyName = null)
    {
        if (EqualityComparer<T>.Default.Equals(field, value))
            return false;
        field = value;
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(propertyName));
        return true;
    }

    protected void RaisePropertyChanged([CallerMemberName] string? propertyName = null)
        => PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(propertyName));
}

public sealed class BridgeEvalResponse
{
    [JsonPropertyName("result")] public string? Result { get; set; }
    [JsonPropertyName("error")] public string? Error { get; set; }
}

public sealed class ChunkEnvelope<T>
{
    [JsonPropertyName("done")] public bool Done { get; set; }
    [JsonPropertyName("next_cursor")] public int NextCursor { get; set; }
    [JsonPropertyName("total")] public int Total { get; set; }
    [JsonPropertyName("items")] public List<T> Items { get; set; } = [];
}

public sealed class ActorRosterDto
{
    [JsonPropertyName("id")] public int Id { get; set; }
    [JsonPropertyName("name")] public string Name { get; set; } = "";
    [JsonPropertyName("level")] public int Level { get; set; }
    [JsonPropertyName("hp")] public int Hp { get; set; }
    [JsonPropertyName("mhp")] public int Mhp { get; set; }
    [JsonPropertyName("in_party")] public bool InParty { get; set; }
    [JsonPropertyName("is_active")] public bool IsActive { get; set; }
    [JsonPropertyName("party_index")] public int PartyIndex { get; set; }
}

public sealed class ActorRosterItem : ObservableObject
{
    private int _id;
    private string _name = "";
    private int _level;
    private int _hp;
    private int _mhp;
    private bool _inParty;
    private bool _isActive;
    private int _partyIndex = -1;

    public int Id { get => _id; set => SetProperty(ref _id, value); }
    public string Name { get => _name; set => SetProperty(ref _name, value); }
    public int Level { get => _level; set => SetProperty(ref _level, value); }
    public int Hp { get => _hp; set => SetProperty(ref _hp, value); }
    public int Mhp { get => _mhp; set => SetProperty(ref _mhp, value); }

    public bool InParty
    {
        get => _inParty;
        set { if (SetProperty(ref _inParty, value)) RaisePropertyChanged(nameof(PartyBadge)); }
    }

    public bool IsActive
    {
        get => _isActive;
        set { if (SetProperty(ref _isActive, value)) RaisePropertyChanged(nameof(PartyBadge)); }
    }

    public int PartyIndex
    {
        get => _partyIndex;
        set { if (SetProperty(ref _partyIndex, value)) RaisePropertyChanged(nameof(PartyBadge)); }
    }

    public string PartyBadge => !InParty
        ? ""
        : IsActive
            ? $"Party #{PartyIndex + 1}"
            : $"Reserve #{PartyIndex + 1}";

    public void UpdateFrom(ActorRosterDto dto)
    {
        Id = dto.Id;
        Name = dto.Name;
        Level = dto.Level;
        Hp = dto.Hp;
        Mhp = dto.Mhp;
        InParty = dto.InParty;
        IsActive = dto.IsActive;
        PartyIndex = dto.PartyIndex;
    }
}

public sealed class ActorCoreDto
{
    [JsonPropertyName("found")] public bool Found { get; set; }
    [JsonPropertyName("id")] public int Id { get; set; }
    [JsonPropertyName("name")] public string Name { get; set; } = "";
    [JsonPropertyName("nickname")] public string Nickname { get; set; } = "";
    [JsonPropertyName("class_id")] public int ClassId { get; set; }
    [JsonPropertyName("level")] public int Level { get; set; }
    [JsonPropertyName("hp")] public int Hp { get; set; }
    [JsonPropertyName("mhp")] public int Mhp { get; set; }
    [JsonPropertyName("mp")] public int Mp { get; set; }
    [JsonPropertyName("mmp")] public int Mmp { get; set; }
    [JsonPropertyName("tp")] public int Tp { get; set; }
    [JsonPropertyName("mtp")] public int Mtp { get; set; }
    [JsonPropertyName("params")] public int[] Params { get; set; } = new int[8];
    [JsonPropertyName("param_plus")] public int[] ParamPlus { get; set; } = new int[8];
    [JsonPropertyName("states")] public int[] States { get; set; } = [];
    [JsonPropertyName("equips")] public string[] Equips { get; set; } = [];
}

public sealed class IvarEntryDto
{
    [JsonPropertyName("k")] public string Key { get; set; } = "";
    [JsonPropertyName("v")] public JsonElement Value { get; set; }

    public string DisplayValue => Value.ValueKind switch
    {
        JsonValueKind.Null => "nil",
        JsonValueKind.True => "true",
        JsonValueKind.False => "false",
        JsonValueKind.String => Value.GetString() ?? "",
        _ => Value.GetRawText()
    };
}

public sealed class ActorDetailPacketDto
{
    [JsonPropertyName("core")] public ActorCoreDto? Core { get; set; }
    [JsonPropertyName("ivars")] public ChunkEnvelope<IvarEntryDto>? Ivars { get; set; }
}

public sealed class ParamRowViewModel : ObservableObject
{
    private int _effectiveValue;
    private int _plusValue;

    public int Index { get; init; }
    public string Label { get; init; } = "";

    public int EffectiveValue
    {
        get => _effectiveValue;
        set => SetProperty(ref _effectiveValue, value);
    }

    public int PlusValue
    {
        get => _plusValue;
        set => SetProperty(ref _plusValue, value);
    }
}

public sealed class ActorDraftViewModel : ObservableObject
{
    private static readonly string[] ParamLabels =
        ["MHP (0)", "MMP (1)", "ATK (2)", "DEF (3)", "MAT (4)", "MDF (5)", "AGI (6)", "LUK (7)"];

    private int _id;
    private string _name = "";
    private string _nickname = "";
    private int _classId;
    private int _level;
    private int _hp;
    private int _mhp;
    private int _mp;
    private int _mmp;
    private int _tp;
    private int _mtp = 100;
    private string _statesSummary = "None";
    private string _ivarProgressText = "0 / 0";

    public ActorDraftViewModel()
    {
        for (int i = 0; i < 8; i++)
            ParamRows.Add(new ParamRowViewModel { Index = i, Label = ParamLabels[i] });
    }

    public int Id { get => _id; set => SetProperty(ref _id, value); }
    public string Name { get => _name; set => SetProperty(ref _name, value); }
    public string Nickname { get => _nickname; set => SetProperty(ref _nickname, value); }
    public int ClassId { get => _classId; set => SetProperty(ref _classId, value); }
    public int Level { get => _level; set => SetProperty(ref _level, value); }
    public int Hp { get => _hp; set => SetProperty(ref _hp, value); }
    public int Mhp { get => _mhp; set => SetProperty(ref _mhp, value); }
    public int Mp { get => _mp; set => SetProperty(ref _mp, value); }
    public int Mmp { get => _mmp; set => SetProperty(ref _mmp, value); }
    public int Tp { get => _tp; set => SetProperty(ref _tp, value); }
    public int Mtp { get => _mtp; set => SetProperty(ref _mtp, value); }
    public string StatesSummary { get => _statesSummary; set => SetProperty(ref _statesSummary, value); }
    public string IvarProgressText { get => _ivarProgressText; set => SetProperty(ref _ivarProgressText, value); }

    public ObservableCollection<ParamRowViewModel> ParamRows { get; } = [];
    public ObservableCollection<string> Equips { get; } = [];
    public ObservableCollection<IvarEntryDto> CustomIvars { get; } = [];

    public void ApplyCore(ActorCoreDto core, bool overwriteEditableFields)
    {
        Id = core.Id;
        Mhp = core.Mhp;
        Mmp = core.Mmp;
        Mtp = core.Mtp;

        if (overwriteEditableFields)
        {
            Name = core.Name;
            Nickname = core.Nickname;
            ClassId = core.ClassId;
            Level = core.Level;
            Hp = core.Hp;
            Mp = core.Mp;
            Tp = core.Tp;
        }

        for (int i = 0; i < 8; i++)
        {
            ParamRows[i].EffectiveValue = i < core.Params.Length ? core.Params[i] : 0;
            if (overwriteEditableFields)
                ParamRows[i].PlusValue = i < core.ParamPlus.Length ? core.ParamPlus[i] : 0;
        }

        StatesSummary = core.States.Length == 0
            ? "States: None"
            : $"States ({core.States.Length}): [{string.Join(", ", core.States)}]";

        Equips.Clear();
        for (int i = 0; i < core.Equips.Length; i++)
            Equips.Add($"Slot {i}: {core.Equips[i]}");
    }
}

public sealed class FlagBundlePacketDto
{
    [JsonPropertyName("done")] public bool Done { get; set; }
    [JsonPropertyName("next_sec")] public int NextSec { get; set; }
    [JsonPropertyName("next_idx")] public int NextIdx { get; set; }
    [JsonPropertyName("totals")] public int[] Totals { get; set; } = [0, 0, 0];
    [JsonPropertyName("switches")] public List<JsonElement[]> Switches { get; set; } = [];
    [JsonPropertyName("variables")] public List<JsonElement[]> Variables { get; set; } = [];
    [JsonPropertyName("self_switches")] public List<JsonElement[]> SelfSwitches { get; set; } = [];
}

public sealed class SwitchRowViewModel : ObservableObject
{
    private string _name = "";
    private bool _value;

    public int Id { get; init; }
    public string Name { get => _name; set => SetProperty(ref _name, value); }
    public bool Value { get => _value; set => SetProperty(ref _value, value); }
}

public sealed class VariableRowViewModel : ObservableObject
{
    private string _name = "";
    private string _rawValue = "0";

    public int Id { get; init; }
    public string Name { get => _name; set => SetProperty(ref _name, value); }
    public string RawValue { get => _rawValue; set => SetProperty(ref _rawValue, value); }
}

public sealed class SelfSwitchRowViewModel : ObservableObject
{
    private bool _value;

    public int MapId { get; init; }
    public int EventId { get; init; }
    public string Key { get; init; } = "A";
    public string CompositeKey => $"[{MapId}, {EventId}, \"{Key}\"]";
    public bool Value { get => _value; set => SetProperty(ref _value, value); }
}
