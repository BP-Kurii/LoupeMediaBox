// What the Forms designer sets besides the settings: the layers the box starts with, a document
// file, and another box to sync with. They take effect when the form is built (EndInit, which
// InitializeComponent calls) and again whenever they change later.

using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Drawing.Design;
using Lmb;

namespace Lmb.WinForms;

public partial class LoupeMediaBoxControl : ISupportInitialize
{
    private const string ContentCategory = "LoupeMediaBox: Content";
    private bool initializing, contentApplied, syncedByProperty;
    private string documentFile = "", layerBaseDirectory = "";
    private LoupeMediaBoxControl? syncWith;

    /// <summary>The layers the box starts with (bottom first): pictures, videos, groups, texts with
    /// their settings and styles. Built after the form's InitializeComponent; changing the list
    /// later builds them again (replacing the box's layers).</summary>
    [Category(ContentCategory), Description("The layers the box starts with (bottom first): files, groups and texts with their settings and styles."),
     DesignerSerializationVisibility(DesignerSerializationVisibility.Content),
     Editor("System.ComponentModel.Design.CollectionEditor, System.Design", typeof(UITypeEditor))]
    public LayerDefinitionCollection LayerDefinitions { get; } = new();

    /// <summary>A .lmb file (or a description in a .json file) loaded before the layer definitions.</summary>
    [Category(ContentCategory), Description("A .lmb file (or a description .json) the box starts with; relative to LayerBaseDirectory or absolute."),
     DefaultValue(""), Editor("System.Windows.Forms.Design.FileNameEditor, System.Design", typeof(UITypeEditor))]
    public string DocumentFile
    {
        get => documentFile;
        set
        {
            documentFile = value ?? "";
            ContentChanged();
        }
    }

    /// <summary>The folder relative sources are in (relative to the application folder); empty: the application folder.</summary>
    [Category(ContentCategory), Description("The folder relative layer sources and the document file are in (relative to the application folder); empty: the application folder."),
     DefaultValue("")]
    public string LayerBaseDirectory
    {
        get => layerBaseDirectory;
        set
        {
            layerBaseDirectory = value ?? "";
            ContentChanged();
        }
    }

    /// <summary>Another box whose zoom, pan and markers this one shares (see the Sync settings).</summary>
    [Category("LoupeMediaBox: Sync"), Description("Another LoupeMediaBox whose zoom, pan and markers this one shares."), DefaultValue(null)]
    public LoupeMediaBoxControl? SyncWith
    {
        get => syncWith;
        set
        {
            syncWith = value == this ? null : value;
            ApplySync();
            Invalidate();
        }
    }

    /// <summary>What went wrong building the designer content (missing sources, unreadable files).</summary>
    [Browsable(false), DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
    public IReadOnlyList<string> ContentWarnings { get; private set; } = Array.Empty<string>();

    public void BeginInit() => initializing = true;

    public void EndInit()
    {
        initializing = false;
        ApplyContent();
        ApplySync();
    }

    /// <summary>Builds the designer content again: the document file, then the layer definitions.</summary>
    public void ApplyContent()
    {
        if (box == null || initializing)
            return;
        if (LayerDefinitions.Count == 0 && documentFile.Length == 0)
        {
            if (contentApplied) // (the list was emptied: its layers go)
                box.Layers.Clear();
            contentApplied = false;
            return;
        }
        ContentWarnings = DesignerContent.Apply(box, documentFile, LayerDefinitions, layerBaseDirectory);
        contentApplied = true;
    }

    private void ContentChanged()
    {
        if (!initializing)
            ApplyContent();
        Invalidate();
    }

    private void ApplySync()
    {
        if (box == null || initializing)
            return;
        if (syncWith?.box != null)
        {
            box.Sync.With(syncWith.box);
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
        if (documentFile.Length > 0)
            parts.Add(System.IO.Path.GetFileName(documentFile));
        if (LayerDefinitions.Count > 0)
            parts.Add(LayerDefinitions.Count == 1 ? "1 layer" : $"{LayerDefinitions.Count} layers");
        if (syncWith != null)
            parts.Add("synced with " + (string.IsNullOrEmpty(syncWith.Name) ? "another box" : syncWith.Name));
        return string.Join(", ", parts);
    }
}
