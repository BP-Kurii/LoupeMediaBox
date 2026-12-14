// What XAML sets besides the settings: the layers the box starts with, a document file, and
// another box to sync with. They take effect when the element is initialized (EndInit) and
// again whenever they change later.
//
//   xmlns:lmb="https://github.com/BP-Kurii/LoupeMediaBox"
//   <lmb:LoupeMediaBoxControl x:Name="left" LayerBaseDirectory="images" SyncWith="{x:Reference right}">
//     <lmb:LoupeMediaBoxControl.LayerDefinitions>
//       <lmb:LayerDefinition Source="photo.jpg"/>
//       <lmb:LayerDefinition Kind="Text" Text="Hello" FontSize="48" TextColor="White"/>
//     </lmb:LoupeMediaBoxControl.LayerDefinitions>
//   </lmb:LoupeMediaBoxControl>

using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Windows;
using Lmb;

namespace Lmb.Wpf;

public partial class LoupeMediaBoxControl
{
    private const string ContentCategory = "LoupeMediaBox: Content";
    private bool initializing, contentApplied, syncedByProperty;

    /// <summary>The layers the box starts with (bottom first): files, groups and texts with their
    /// settings and styles. Changing the list later builds them again (replacing the box's layers).</summary>
    [Category(ContentCategory), Description("The layers the box starts with (bottom first): files, groups and texts with their settings and styles.")]
    public LayerDefinitionCollection LayerDefinitions { get; } = new();

    public static readonly DependencyProperty DocumentFileProperty = DependencyProperty.Register(
        nameof(DocumentFile), typeof(string), typeof(LoupeMediaBoxControl),
        new PropertyMetadata("", (d, _) => ((LoupeMediaBoxControl)d).ContentChanged()));

    /// <summary>A .lmb file (or a description in a .json file) loaded before the layer definitions.</summary>
    [Category(ContentCategory), Description("A .lmb file (or a description .json) the box starts with; relative to LayerBaseDirectory or absolute.")]
    public string DocumentFile
    {
        get => (string)GetValue(DocumentFileProperty);
        set => SetValue(DocumentFileProperty, value ?? "");
    }

    public static readonly DependencyProperty LayerBaseDirectoryProperty = DependencyProperty.Register(
        nameof(LayerBaseDirectory), typeof(string), typeof(LoupeMediaBoxControl),
        new PropertyMetadata("", (d, _) => ((LoupeMediaBoxControl)d).ContentChanged()));

    /// <summary>The folder relative sources are in (relative to the application folder); empty: the application folder.</summary>
    [Category(ContentCategory), Description("The folder relative layer sources and the document file are in (relative to the application folder); empty: the application folder.")]
    public string LayerBaseDirectory
    {
        get => (string)GetValue(LayerBaseDirectoryProperty);
        set => SetValue(LayerBaseDirectoryProperty, value ?? "");
    }

    public static readonly DependencyProperty SyncWithProperty = DependencyProperty.Register(
        nameof(SyncWith), typeof(LoupeMediaBoxControl), typeof(LoupeMediaBoxControl),
        new PropertyMetadata(null, (d, _) => ((LoupeMediaBoxControl)d).ApplySync()));

    /// <summary>Another box whose zoom, pan and markers this one shares (see the Sync settings):
    /// SyncWith="{x:Reference other}" or "{Binding ElementName=other}".</summary>
    [Category("LoupeMediaBox: Sync"), Description("Another LoupeMediaBox whose zoom, pan and markers this one shares.")]
    public LoupeMediaBoxControl? SyncWith
    {
        get => (LoupeMediaBoxControl?)GetValue(SyncWithProperty);
        set => SetValue(SyncWithProperty, value);
    }

    /// <summary>What went wrong building the designer content (missing sources, unreadable files).</summary>
    [Browsable(false)]
    public IReadOnlyList<string> ContentWarnings { get; private set; } = Array.Empty<string>();

    public override void BeginInit()
    {
        initializing = true;
        base.BeginInit();
    }

    public override void EndInit()
    {
        base.EndInit();
        initializing = false;
        ApplyContent();
        ApplySync();
    }

    /// <summary>Builds the designer content again: the document file, then the layer definitions.</summary>
    public void ApplyContent()
    {
        if (box == null || initializing)
            return;
        if (LayerDefinitions.Count == 0 && string.IsNullOrEmpty(DocumentFile))
        {
            if (contentApplied) // (the list was emptied: its layers go)
                box.Layers.Clear();
            contentApplied = false;
            return;
        }
        ContentWarnings = DesignerContent.Apply(box, DocumentFile, LayerDefinitions, LayerBaseDirectory);
        contentApplied = true;
    }

    private void ContentChanged()
    {
        if (!initializing)
            ApplyContent();
        if (box == null)
            InvalidateVisual();
    }

    private void ApplySync()
    {
        if (box == null || initializing)
            return;
        LoupeMediaBoxControl? other = SyncWith == this ? null : SyncWith;
        if (other?.box != null)
        {
            box.Sync.With(other.box);
            syncedByProperty = true;
        }
        else if (syncedByProperty) // (only what this property did: a sync made in code stays)
        {
            box.Sync.Unsync();
            syncedByProperty = false;
        }
    }

    // the designer placeholder's second line: what the box will show
    private string ContentSummary()
    {
        var parts = new List<string>();
        if (!string.IsNullOrEmpty(DocumentFile))
            parts.Add(System.IO.Path.GetFileName(DocumentFile));
        if (LayerDefinitions.Count > 0)
            parts.Add(LayerDefinitions.Count == 1 ? "1 layer" : $"{LayerDefinitions.Count} layers");
        if (SyncWith != null)
            parts.Add("synced with " + (string.IsNullOrEmpty(SyncWith.Name) ? "another box" : SyncWith.Name));
        return string.Join(", ", parts);
    }
}
