using System.Globalization;
using System.Text;

namespace RpgMakerBridgeGui.Services;

public static class RgssScripts
{
    public const string HelpersPrelude = """
unless defined?(RpgMakerBridge_Json)
  def RpgMakerBridge_Json(obj, depth = 0)
    return "null" if obj.nil?
    return "true" if obj == true
    return "false" if obj == false
    if obj.is_a?(Integer) || obj.is_a?(Float)
      return (obj.finite? ? obj.to_s : "null") rescue "null"
    end
    if obj.is_a?(String)
      s = obj.dup
      s = s.encode("UTF-8", invalid: :replace, undef: :replace, replace: "?") if s.respond_to?(:encode)
      escaped = s.gsub("\\", "\\\\")
                 .gsub("\"", "\\\"")
                 .gsub("\n", "\\n")
                 .gsub("\r", "\\r")
                 .gsub("\t", "\\t")
      return "\"#{escaped}\""
    end
    return RpgMakerBridge_Json(obj.to_s, depth + 1) if obj.is_a?(Symbol)
    return RpgMakerBridge_Json(obj.to_s, depth + 1) if depth >= 4
    if obj.is_a?(Array)
      return "[" + obj.map { |v| RpgMakerBridge_Json(v, depth + 1) }.join(",") + "]"
    end
    if obj.is_a?(Hash)
      pairs = obj.map { |k, v| "#{RpgMakerBridge_Json(k.to_s, depth + 1)}:#{RpgMakerBridge_Json(v, depth + 1)}" }
      return "{" + pairs.join(",") + "}"
    end
    RpgMakerBridge_Json(obj.to_s, depth + 1)
  end
end

unless defined?(RpgMakerBridge_Chunk)
  def RpgMakerBridge_Chunk(total_count, cursor, max_bytes = 24_000)
    items = []
    used = 64
    idx = cursor
    while idx < total_count
      entry = yield(idx)
      if entry
        json_item = RpgMakerBridge_Json(entry)
        item_bytes = json_item.respond_to?(:bytesize) ? json_item.bytesize : json_item.length
        break if !items.empty? && (used + item_bytes + 1) > max_bytes
        items << json_item
        used += item_bytes + 1
      end
      idx += 1
    end
    done = (idx >= total_count)
    "{\"done\":#{done},\"next_cursor\":#{idx},\"total\":#{total_count},\"items\":[#{items.join(',')}]}"
  end
end
""";

    public static string EscapeRubyString(string value)
    {
        var sb = new StringBuilder(value.Length + 8);
        sb.Append('"');
        foreach (char c in value)
        {
            switch (c)
            {
                case '\\': sb.Append("\\\\"); break;
                case '"': sb.Append("\\\""); break;
                case '\n': sb.Append("\\n"); break;
                case '\r': sb.Append("\\r"); break;
                case '\t': sb.Append("\\t"); break;
                case '#': sb.Append("\\#"); break;
                default: sb.Append(c); break;
            }
        }
        sb.Append('"');
        return sb.ToString();
    }

    public static string BuildRosterPageQuery(int cursor, int maxBytes = 24_000) => $$"""
{{HelpersPrelude}}
cursor = {{cursor}}
party_ids = ($game_party && $game_party.respond_to?(:all_members)) ? $game_party.all_members.map { |m| m.respond_to?(:id) ? m.id : nil }.compact : []
active_ids = ($game_party && $game_party.respond_to?(:members)) ? $game_party.members.map { |m| m.respond_to?(:id) ? m.id : nil }.compact : []
total = $game_actors ? $game_actors.size : 0
RpgMakerBridge_Chunk(total, cursor, {{maxBytes}}) do |i|
  a = $game_actors[i]
  next nil unless a
  p_idx = party_ids.index(a.id)
  {
    id: a.id.to_i,
    name: a.respond_to?(:name) ? a.name.to_s : "",
    level: a.respond_to?(:level) ? a.level.to_i : 0,
    hp: a.respond_to?(:hp) ? a.hp.to_i : 0,
    mhp: a.respond_to?(:mhp) ? a.mhp.to_i : (a.respond_to?(:maxhp) ? a.maxhp.to_i : 0),
    in_party: !p_idx.nil?,
    is_active: active_ids.include?(a.id),
    party_index: p_idx || -1
  }
end
""";

public static string BuildActorDetailPageQuery(int actorId, int ivarCursor, int maxBytes = 20_000) => $$$"""
{{{HelpersPrelude}}}
actor_id = {{{actorId}}}
ivar_cursor = {{{ivarCursor}}}
a = ($game_actors && $game_actors[actor_id])
if !a
  "{\"core\":{\"found\":false}}"
else
  ivars = a.instance_variables.map(&:to_s)
  chunk_json = RpgMakerBridge_Chunk(ivars.size, ivar_cursor, {{{maxBytes}}}) do |idx|
    iv_name = ivars[idx]
    val = a.instance_variable_get(iv_name)
    { k: iv_name, v: (val.is_a?(Numeric) || val == true || val == false || val.nil?) ? val : val.inspect }
  end
  if ivar_cursor == 0
    core = {
      found: true,
      id: a.id.to_i,
      name: a.respond_to?(:name) ? a.name.to_s : "",
      nickname: a.respond_to?(:nickname) ? a.nickname.to_s : "",
      class_id: a.respond_to?(:class_id) ? a.class_id.to_i : 0,
      level: a.respond_to?(:level) ? a.level.to_i : 0,
      hp: a.hp.to_i,
      mhp: a.respond_to?(:mhp) ? a.mhp.to_i : (a.respond_to?(:maxhp) ? a.maxhp.to_i : 0),
      mp: a.respond_to?(:mp) ? a.mp.to_i : (a.respond_to?(:sp) ? a.sp.to_i : 0),
      mmp: a.respond_to?(:mmp) ? a.mmp.to_i : (a.respond_to?(:maxsp) ? a.maxsp.to_i : 0),
      tp: a.respond_to?(:tp) ? a.tp.to_i : 0,
      mtp: a.respond_to?(:max_tp) ? a.max_tp.to_i : 100,
      params: (0..7).map { |k| a.respond_to?(:param) ? a.param(k).to_i : 0 },
      param_plus: (a.instance_variable_defined?(:@param_plus) && a.instance_variable_get(:@param_plus).is_a?(Array)) ? a.instance_variable_get(:@param_plus).map(&:to_i) : Array.new(8, 0),
      states: (a.respond_to?(:states) && a.states.is_a?(Array)) ? a.states.map { |s| s.respond_to?(:id) ? s.id.to_i : s.to_i } : [],
      equips: (a.respond_to?(:equips) && a.equips.is_a?(Array)) ? a.equips.map { |eq| eq.nil? ? "nil" : eq.inspect } : []
    }
    "{\"core\":#{RpgMakerBridge_Json(core)},\"ivars\":#{chunk_json}}"
  else
    "{\"ivars\":#{chunk_json}}"
  end
end
""";

    public static string BuildApplyActorEditsQuery(
        int actorId,
        string name,
        string nickname,
        int classId,
        int level,
        bool useChangeLevel,
        int hp,
        int mp,
        int tp,
        int[] paramPlus)
    {
        string plusLiteral = "[" + string.Join(", ", paramPlus.Select(p => p.ToString(CultureInfo.InvariantCulture))) + "]";
        string levelExpr = useChangeLevel
            ? $"if a.respond_to?(:change_level) && a.level != {level}; a.change_level({level}, false); else; a.instance_variable_set(:@level, {level}); end"
            : $"a.instance_variable_set(:@level, {level})";

        return $$"""
a = ($game_actors && $game_actors[{{actorId}}])
if a
  a.name = {{EscapeRubyString(name)}} if a.respond_to?(:name=)
  a.instance_variable_set(:@nickname, {{EscapeRubyString(nickname)}}) if a.instance_variable_defined?(:@nickname)
  a.instance_variable_set(:@class_id, {{classId}}) if a.instance_variable_defined?(:@class_id)
  a.instance_variable_set(:@param_plus, {{plusLiteral}}) if a.instance_variable_defined?(:@param_plus)
  {{levelExpr}}
  mhp = a.respond_to?(:mhp) ? a.mhp : (a.respond_to?(:maxhp) ? a.maxhp : {{hp}})
  mmp = a.respond_to?(:mmp) ? a.mmp : (a.respond_to?(:maxsp) ? a.maxsp : {{mp}})
  a.hp = [[{{hp}}, mhp].min, 0].max if a.respond_to?(:hp=)
  if a.respond_to?(:mp=)
    a.mp = [[{{mp}}, mmp].min, 0].max
  elsif a.respond_to?(:sp=)
    a.sp = [[{{mp}}, mmp].min, 0].max
  end
  if a.instance_variable_defined?(:@tp)
    mtp = a.respond_to?(:max_tp) ? a.max_tp : 100
    a.instance_variable_set(:@tp, [[{{tp}}, mtp].min, 0].max)
  end
  a.refresh if a.respond_to?(:refresh)
  "ok"
else
  "missing"
end
""";
    }

    public static string BuildFullHealQuery(int actorId) => $$"""
a = ($game_actors && $game_actors[{{actorId}}])
if a
  a.hp = a.respond_to?(:mhp) ? a.mhp : a.maxhp
  if a.respond_to?(:mp=)
    a.mp = a.respond_to?(:mmp) ? a.mmp : a.maxsp
  elsif a.respond_to?(:sp=)
    a.sp = a.maxsp
  end
  a.instance_variable_set(:@tp, (a.respond_to?(:max_tp) ? a.max_tp : 100)) if a.instance_variable_defined?(:@tp)
  a.refresh if a.respond_to?(:refresh)
  "ok"
else
  "missing"
end
""";

    public static string BuildClearStatesQuery(int actorId) => $$"""
a = ($game_actors && $game_actors[{{actorId}}])
if a
  if a.respond_to?(:states) && a.respond_to?(:erase_state)
    a.states.dup.each { |s| a.erase_state(s.respond_to?(:id) ? s.id : s) }
  elsif a.respond_to?(:clear_states)
    a.clear_states
  end
  a.refresh if a.respond_to?(:refresh)
  "ok"
else
  "missing"
end
""";

    public static string BuildPartyActionQuery(string action, int actorId, int fromIdx = -1, int toIdx = -1) => action switch
    {
        "add" => $"($game_party && $game_actors && $game_actors[{actorId}]) ? ($game_party.add_actor({actorId}); \"ok\") : \"err\"",
        "remove" => $"($game_party && $game_actors && $game_actors[{actorId}]) ? ($game_party.remove_actor({actorId}); \"ok\") : \"err\"",
        "move" => $$"""
if $game_party && $game_party.instance_variable_defined?(:@members)
  m = $game_party.instance_variable_get(:@members)
  if m.is_a?(Array) && {{fromIdx}} >= 0 && {{fromIdx}} < m.size && {{toIdx}} >= 0 && {{toIdx}} < m.size
    item = m.delete_at({{fromIdx}})
    m.insert({{toIdx}}, item)
    $game_player.refresh if defined?($game_player) && $game_player && $game_player.respond_to?(:refresh)
    "ok"
  else
    "bounds"
  end
else
  "err"
end
""",
        _ => "\"noop\""
    };

    public static string BuildBundledFlagsPageQuery(int sec, int idx, int maxBytes = 24_000) => $$"""
{{HelpersPrelude}}
sec = {{sec}}
idx = {{idx}}
max_bytes = {{maxBytes}}
used = 96
sw_out = []
var_out = []
ssw_out = []

sw_names  = ($data_system && $data_system.respond_to?(:switches))  ? $data_system.switches  : []
var_names = ($data_system && $data_system.respond_to?(:variables)) ? $data_system.variables : []
sw_total  = sw_names ? sw_names.size : 0
var_total = var_names ? var_names.size : 0
ssw_hash  = ($game_self_switches && $game_self_switches.instance_variable_defined?(:@data)) ? $game_self_switches.instance_variable_get(:@data) : {}
ssw_keys  = ssw_hash.is_a?(Hash) ? ssw_hash.keys : []
ssw_total = ssw_keys.size

full = false
while sec <= 2 && !full
  if sec == 0
    idx = 1 if idx < 1
    while idx < sw_total
      item = RpgMakerBridge_Json([idx, sw_names[idx].to_s, !!$game_switches[idx]])
      b = item.respond_to?(:bytesize) ? item.bytesize : item.length
      if (used + b + 1) > max_bytes && (sw_out.size + var_out.size + ssw_out.size) > 0
        full = true; break
      end
      sw_out << item; used += b + 1; idx += 1
    end
    if !full && idx >= sw_total
      sec = 1; idx = 1
    end
  elsif sec == 1
    idx = 1 if idx < 1
    while idx < var_total
      val = $game_variables[idx]
      safe_val = (val.is_a?(Numeric) || val.is_a?(String) || val == true || val == false || val.nil?) ? val : val.inspect
      item = RpgMakerBridge_Json([idx, var_names[idx].to_s, safe_val])
      b = item.respond_to?(:bytesize) ? item.bytesize : item.length
      if (used + b + 1) > max_bytes && (sw_out.size + var_out.size + ssw_out.size) > 0
        full = true; break
      end
      var_out << item; used += b + 1; idx += 1
    end
    if !full && idx >= var_total
      sec = 2; idx = 0
    end
  elsif sec == 2
    idx = 0 if idx < 0
    while idx < ssw_total
      k = ssw_keys[idx]
      item = RpgMakerBridge_Json([k[0].to_i, k[1].to_i, k[2].to_s, !!ssw_hash[k]])
      b = item.respond_to?(:bytesize) ? item.bytesize : item.length
      if (used + b + 1) > max_bytes && (sw_out.size + var_out.size + ssw_out.size) > 0
        full = true; break
      end
      ssw_out << item; used += b + 1; idx += 1
    end
    if !full && idx >= ssw_total
      sec = 3; idx = 0
    end
  end
end

done = (sec > 2)
"{\"done\":#{done},\"next_sec\":#{sec},\"next_idx\":#{idx},\"totals\":[#{[sw_total - 1, 0].max},#{[var_total - 1, 0].max},#{ssw_total}],\"switches\":[#{sw_out.join(',')}],\"variables\":[#{var_out.join(',')}],\"self_switches\":[#{ssw_out.join(',')}]}"
""";

    public static string BuildSetSwitchQuery(int id, bool value) =>
        $"($game_switches) ? ($game_switches[{id}] = {(value ? "true" : "false")}; \"ok\") : \"err\"";

    public static string BuildSetVariableQuery(int id, string rawValue)
    {
        string rubyVal;
        if (int.TryParse(rawValue, NumberStyles.Integer, CultureInfo.InvariantCulture, out int iVal))
            rubyVal = iVal.ToString(CultureInfo.InvariantCulture);
        else if (double.TryParse(rawValue, NumberStyles.Float, CultureInfo.InvariantCulture, out double dVal))
            rubyVal = dVal.ToString(CultureInfo.InvariantCulture);
        else if (rawValue.Equals("true", StringComparison.OrdinalIgnoreCase))
            rubyVal = "true";
        else if (rawValue.Equals("false", StringComparison.OrdinalIgnoreCase))
            rubyVal = "false";
        else if (rawValue.Equals("nil", StringComparison.OrdinalIgnoreCase) || rawValue.Equals("null", StringComparison.OrdinalIgnoreCase))
            rubyVal = "nil";
        else
            rubyVal = EscapeRubyString(rawValue);

        return $"($game_variables) ? ($game_variables[{id}] = {rubyVal}; \"ok\") : \"err\"";
    }

    public static string BuildSetSelfSwitchQuery(int mapId, int eventId, string key, bool value) =>
        $"($game_self_switches) ? ($game_self_switches[[{mapId}, {eventId}, {EscapeRubyString(key)}]] = {(value ? "true" : "false")}; \"ok\") : \"err\"";
}
