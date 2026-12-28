/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/**
 * Whose number it is.
 *
 * To read a phone number takes some hundred thousand instructions. A search through all contacts, as Folks
 * does it for a query, reads all their numbers for each number that is looked for, and a history has
 * hundreds of them. Here every number of a contact is read once, and found by its national part. That is
 * the same in all numbers that count as a match.
 */
public class Calls.NumberIndex : GLib.Object
{
    private const uint MATCH_MAX = 4;

    private class Entry
    {
        // "keys" holds on to it
        public unowned Folks.Individual individual;
        public E.PhoneNumber? parsed;
    }

    public string? country_code { get; construct; }

    private GLib.HashTable<string, GLib.GenericArray<Entry>> entries =
        new GLib.HashTable<string, GLib.GenericArray<Entry>> (str_hash, str_equal);
    private GLib.HashTable<Folks.Individual, GLib.GenericArray<string>> keys =
        new GLib.HashTable<Folks.Individual, GLib.GenericArray<string>> (direct_hash, direct_equal);

    public NumberIndex (string? country_code)
    {
        Object (country_code: country_code);
    }

    // What cannot be read as a phone number is only found by the same text
    private string get_key (string number, out E.PhoneNumber? parsed)
    {
        parsed = null;
        try
        {
            parsed = E.PhoneNumber.from_string (number, this.country_code);
            return "n" + parsed.get_national_number ();
        }
        catch (GLib.Error e)
        {
            debug ("Failed to convert `%s' to a phone number: %s", number, e.message);
        }
        return "t" + number;
    }

    /** Adds a contact, or reads its numbers again */
    public void add (Folks.Individual individual)
    {
        Gee.Set<Folks.PhoneFieldDetails>? numbers = null;
        var individual_keys = new GLib.GenericArray<string> ();

        remove (individual);
        individual.get ("phone-numbers", out numbers);
        if (numbers == null)
        {
            return;
        }

        foreach (var details in numbers)
        {
            var entry = new Entry ();
            entry.individual = individual;
            var key = get_key (details.value, out entry.parsed);

            unowned GLib.GenericArray<Entry>? same = this.entries[key];
            if (same == null)
            {
                this.entries[key] = new GLib.GenericArray<Entry> ();
                same = this.entries[key];
            }
            same.add (entry);
            individual_keys.add (key);
        }
        this.keys[individual] = individual_keys;
    }

    public void remove (Folks.Individual individual)
    {
        unowned GLib.GenericArray<string>? individual_keys = this.keys[individual];
        if (individual_keys == null)
        {
            return;
        }

        foreach (unowned string key in individual_keys)
        {
            unowned GLib.GenericArray<Entry>? same = this.entries[key];
            if (same == null)
            {
                continue;
            }
            for (int i = same.length - 1; i >= 0; i--)
            {
                if (same[i].individual == individual)
                {
                    same.remove_index (i);
                }
            }
            if (same.length == 0)
            {
                this.entries.remove (key);
            }
        }
        this.keys.remove (individual);
    }

    private static uint get_match (E.PhoneNumber? a, E.PhoneNumber? b)
    {
        if (a == null || b == null)
        {
            return MATCH_MAX;
        }

        switch (a.compare (b))
        {
        case E.PhoneNumberMatch.EXACT:    return MATCH_MAX;
        case E.PhoneNumberMatch.NATIONAL: return 1;
        default:                          return 0;
        }
    }

    // For the same match, as in a Folks.SearchView
    private static int compare (Folks.Individual a, Folks.Individual b)
    {
        var by_name = a.display_name.collate (b.display_name);

        return by_name != 0 ? by_name : a.id.collate (b.id);
    }

    /** The contact that fits the number best, or null */
    public unowned Folks.Individual? look_up (string number)
    {
        E.PhoneNumber? parsed;
        unowned GLib.GenericArray<Entry>? same = this.entries[get_key (number, out parsed)];
        unowned Folks.Individual? best = null;
        uint best_match = 0;

        if (same == null)
        {
            return null;
        }

        foreach (unowned Entry entry in same)
        {
            var match = get_match (entry.parsed, parsed);

            if (match > best_match
                || (match > 0 && match == best_match && compare (entry.individual, best) < 0))
            {
                best = entry.individual;
                best_match = match;
            }
        }
        return best;
    }
}
