using System.Collections;
using System.Reflection;
using System.Text;

// Prints a loaded object graph as an indented tree, for exploring the game's data formats.
static class ObjectDumper
{
    public static string Dump(object root, int maxDepth, int maxItems = 8)
    {
        var sb = new StringBuilder();
        var seen = new HashSet<object>(ReferenceEqualityComparer.Instance);
        Write(sb, "root", root, 0, maxDepth, maxItems, seen);
        return sb.ToString();
    }

    static bool IsLeaf(Type t) =>
        t.IsPrimitive || t.IsEnum || t == typeof(string) || t == typeof(decimal) ||
        t.Namespace == "Microsoft.Xna.Framework" && t.IsValueType;

    static bool IsOpaque(Type t)
    {
        for (var b = t; b != null; b = b.BaseType)
        {
            string n = b.FullName ?? "";
            if (n.StartsWith("Microsoft.Xna.Framework.Graphics.") || n.StartsWith("Microsoft.Xna.Framework.Audio.") ||
                n.StartsWith("System.Threading.") || n.StartsWith("System.Reflection.") || typeof(Delegate).IsAssignableFrom(b))
                return true;
        }
        return false;
    }

    static void Write(StringBuilder sb, string name, object value, int depth, int maxDepth, int maxItems, HashSet<object> seen)
    {
        string pad = new string(' ', depth * 2);
        if (value == null) { sb.AppendLine($"{pad}{name} = null"); return; }
        var t = value.GetType();
        if (IsLeaf(t)) { sb.AppendLine($"{pad}{name} = {value}"); return; }
        if (IsOpaque(t)) { sb.AppendLine($"{pad}{name} : {t.Name} (opaque)"); return; }
        if (!t.IsValueType && !seen.Add(value)) { sb.AppendLine($"{pad}{name} : {t.Name} (seen)"); return; }

        if (value is IEnumerable seq && value is not string)
        {
            var items = seq.Cast<object>().ToList();
            sb.AppendLine($"{pad}{name} : {t.Name} [{items.Count}]");
            if (depth >= maxDepth) return;
            if (value is IDictionary dict)
            {
                int i = 0;
                foreach (DictionaryEntry e in dict)
                {
                    if (i++ >= maxItems) { sb.AppendLine($"{pad}  ..."); break; }
                    Write(sb, $"[{e.Key}]", e.Value, depth + 1, maxDepth, maxItems, seen);
                }
                return;
            }
            for (int i = 0; i < Math.Min(items.Count, maxItems); i++)
                Write(sb, $"[{i}]", items[i], depth + 1, maxDepth, maxItems, seen);
            if (items.Count > maxItems) sb.AppendLine($"{pad}  ...");
            return;
        }

        sb.AppendLine($"{pad}{name} : {t.FullName}");
        if (depth >= maxDepth) return;
        const BindingFlags flags = BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic;
        var members = new SortedDictionary<string, Func<object>>();
        for (var b = t; b != null && b != typeof(object); b = b.BaseType)
            foreach (var f in b.GetFields(flags | BindingFlags.DeclaredOnly))
            {
                // Auto-property backing fields read better under the property's name.
                string n = f.Name.StartsWith("<") ? f.Name[1..f.Name.IndexOf('>')] : f.Name;
                members.TryAdd(n, () => f.GetValue(value));
            }
        foreach (var kv in members)
        {
            object v;
            try { v = kv.Value(); } catch (Exception e) { v = $"<{e.GetType().Name}>"; }
            Write(sb, kv.Key, v, depth + 1, maxDepth, maxItems, seen);
        }
    }
}
