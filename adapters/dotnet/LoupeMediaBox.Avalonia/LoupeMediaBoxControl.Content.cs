// What XAML sets besides the settings: the layers the box starts with, a document file, and
// another box to sync with. They take effect when the control is initialized (after XAML set
// its properties) and again whenever they change later.
//
//   xmlns:lmb="clr-namespace:Lmb.Avalonia;assembly=LoupeMediaBox.Avalonia"
//   xmlns:lmbcore="clr-namespace:Lmb;assembly=LoupeMediaBox.Core"
//   <lmb:LoupeMediaBoxControl Name="left" LayerBaseDirectory="images" SyncWith="{Binding #right}">
//     <lmb:LoupeMediaBoxControl.LayerDefinitions>
//       <lmbcore:LayerDefinition Source="photo.jpg"/>
//     </lmb:LoupeMediaBoxControl.LayerDefinitions>
//   </lmb:LoupeMediaBoxControl>

using System;
using System.Collections.Generic;
using System.ComponentModel;
using Avalonia;
using Lmb;

namespace Lmb.Avalonia;

public partial class LoupeMediaBoxControl
{
    private const string ContentCategory = "LoupeMediaBox: Content";
    private bool contentApplied, syncedByProperty;

    /// <summary>The layers the box starts with (bottom first): files, groups and texts with their
    /// settings and styles. Changing the list later builds them again (replacing the box's layers).</summary>
    [Category(ContentCategory), Description("The layers the box starts with (bottom first): files, groups and texts with their settings and styles.")]
    public LayerDefinitionCollection LayerDefinitions { get; } = new();

    public static readonly StyledProperty<string> DocumentFileProperty =
        AvaloniaProperty.Register<LoupeMediaBoxControl, string>(nameof(DocumentFile), "");

    /// <summary>A .lmb file (or a description in a .json file) loaded before the layer definitions.</summary>
    [Category(ContentCategory), Description("A .lmb file (or a description .json) the box starts with; relative to LayerBaseDirectory or absolute.")]
    public string DocumentFile
    {
        get => GetValue(DocumentFileProperty);
        set => SetValue(DocumentFileProperty, value ?? "");
    }

    public static readonly StyledProperty<string> LayerBaseDirectoryProperty =
        AvaloniaProperty.Register<LoupeMediaBoxControl, string>(nameof(LayerBaseDirectory), "");

    /// <summary>The folder relative sources are in (relative to the application folder); empty: the application folder.</summary>
    [Category(ContentCategory), Description("The folder relative layer sources and the document file are in (relative to the application folder); empty: the application folder.")]
    public string LayerBaseDirectory
    {
        get => GetValue(LayerBaseDirectoryProperty);
        set => SetValue(LayerBaseDirectoryProperty, value ?? "");
    }

    public static readonly StyledProperty<LoupeMediaBoxControl?> SyncWithProperty =
        AvaloniaProperty.Register<LoupeMediaBoxControl, LoupeMediaBoxControl?>(nameof(SyncWith));

    /// <summary>Another box whose zoom, pan and markers this one shares (see the Sync settings).</summary>
    [Category("LoupeMediaBox: Sync"), Description("Another LoupeMediaBox whose zoom, pan and markers this one shares.")]
    public LoupeMediaBoxControl? SyncWith
    {
        get => GetValue(SyncWithProperty);
        set => SetValue(SyncWithProperty, value);
    }

    /// <summary>What went wrong building the designer content (missing sources, unreadable files).</summary>
    public IReadOnlyList<string> ContentWarnings { get; private set; } = Array.Empty<string>();

    private static void RegisterContentProperties()
    {
        DocumentFileProperty.Changed.AddClassHandler<LoupeMediaBoxControl>((c, _) => c.ContentChanged());
        LayerBaseDirectoryProperty.Changed.AddClassHandler<LoupeMediaBoxControl>((c, _) => c.ContentChanged());
        SyncWithProperty.Changed.AddClassHandler<LoupeMediaBoxControl>((c, _) => c.ApplySync());
    }

    private void InitContent()
    {
        LayerDefinitions.Changed += (_, _) => ContentChanged();
        Initialized += (_, _) =>
        {
            ApplyContent();
            ApplySync();
        };
    }

    /// <summary>Builds the designer content again: the document file, then the layer definitions.</summary>
    public void ApplyContent()
    {
        if (!IsInitialized)
            return;
        if (LayerDefinitions.Count == 0 && string.IsNullOrEmpty(DocumentFile))
        {
            if (contentApplied) // (the list was emptied: its layers go)
                Box.Layers.Clear();
            contentApplied = false;
            return;
        }
        ContentWarnings = DesignerContent.Apply(Box, DocumentFile, LayerDefinitions, LayerBaseDirectory);
        contentApplied = true;
    }

    private void ContentChanged() => ApplyContent();

    private void ApplySync()
    {
        if (!IsInitialized)
            return;
        LoupeMediaBoxControl? other = SyncWith == this ? null : SyncWith;
        if (other != null)
        {
            Box.Sync.With(other.Box);
            syncedByProperty = true;
        }
        else if (syncedByProperty) // (only what this property did: a sync made in code stays)
        {
            Box.Sync.Unsync();
            syncedByProperty = false;
        }
    }
}
