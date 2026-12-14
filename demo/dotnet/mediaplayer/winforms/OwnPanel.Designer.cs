#nullable disable

namespace Lmb.Demo.MediaPlayer
{
    partial class OwnPanel
    {
        /// <summary>Required designer variable.</summary>
        private System.ComponentModel.IContainer components = null;

        /// <summary>Clean up any resources being used.</summary>
        /// <param name="disposing">true if managed resources should be disposed; otherwise, false.</param>
        protected override void Dispose(bool disposing)
        {
            if (disposing && (components != null))
            {
                components.Dispose();
            }
            base.Dispose(disposing);
        }

        #region Component Designer generated code

        /// <summary>
        /// Required method for Designer support - do not modify
        /// the contents of this method with the code editor.
        /// </summary>
        private void InitializeComponent()
        {
            this.row = new System.Windows.Forms.FlowLayoutPanel();
            this.playButton = new System.Windows.Forms.Button();
            this.stopButton = new System.Windows.Forms.Button();
            this.prevFrameButton = new System.Windows.Forms.Button();
            this.nextFrameButton = new System.Windows.Forms.Button();
            this.timeTrack = new System.Windows.Forms.TrackBar();
            this.timeLabel = new System.Windows.Forms.Label();
            this.speedBox = new System.Windows.Forms.ComboBox();
            this.repeatCheck = new System.Windows.Forms.CheckBox();
            this.muteButton = new System.Windows.Forms.Button();
            this.volumeTrack = new System.Windows.Forms.TrackBar();
            this.fullscreenButton = new System.Windows.Forms.Button();
            this.row.SuspendLayout();
            ((System.ComponentModel.ISupportInitialize)(this.timeTrack)).BeginInit();
            ((System.ComponentModel.ISupportInitialize)(this.volumeTrack)).BeginInit();
            this.SuspendLayout();
            //
            // row
            //
            this.row.Controls.Add(this.playButton);
            this.row.Controls.Add(this.stopButton);
            this.row.Controls.Add(this.prevFrameButton);
            this.row.Controls.Add(this.nextFrameButton);
            this.row.Controls.Add(this.timeTrack);
            this.row.Controls.Add(this.timeLabel);
            this.row.Controls.Add(this.speedBox);
            this.row.Controls.Add(this.repeatCheck);
            this.row.Controls.Add(this.muteButton);
            this.row.Controls.Add(this.volumeTrack);
            this.row.Controls.Add(this.fullscreenButton);
            this.row.Dock = System.Windows.Forms.DockStyle.Fill;
            this.row.Location = new System.Drawing.Point(0, 0);
            this.row.Name = "row";
            this.row.Padding = new System.Windows.Forms.Padding(4);
            this.row.Size = new System.Drawing.Size(900, 40);
            this.row.TabIndex = 0;
            this.row.WrapContents = false;
            //
            // playButton
            //
            this.playButton.AutoSize = true;
            this.playButton.FlatStyle = System.Windows.Forms.FlatStyle.Flat;
            this.playButton.Name = "playButton";
            this.playButton.TabIndex = 0;
            this.playButton.Text = "Play";
            this.playButton.Click += new System.EventHandler(this.Play_Click);
            //
            // stopButton
            //
            this.stopButton.AutoSize = true;
            this.stopButton.FlatStyle = System.Windows.Forms.FlatStyle.Flat;
            this.stopButton.Name = "stopButton";
            this.stopButton.TabIndex = 1;
            this.stopButton.Text = "Stop";
            this.stopButton.Click += new System.EventHandler(this.Stop_Click);
            //
            // prevFrameButton
            //
            this.prevFrameButton.AutoSize = true;
            this.prevFrameButton.FlatStyle = System.Windows.Forms.FlatStyle.Flat;
            this.prevFrameButton.Name = "prevFrameButton";
            this.prevFrameButton.TabIndex = 2;
            this.prevFrameButton.Text = "|<";
            this.prevFrameButton.Click += new System.EventHandler(this.PrevFrame_Click);
            //
            // nextFrameButton
            //
            this.nextFrameButton.AutoSize = true;
            this.nextFrameButton.FlatStyle = System.Windows.Forms.FlatStyle.Flat;
            this.nextFrameButton.Name = "nextFrameButton";
            this.nextFrameButton.TabIndex = 3;
            this.nextFrameButton.Text = ">|";
            this.nextFrameButton.Click += new System.EventHandler(this.NextFrame_Click);
            //
            // timeTrack
            //
            this.timeTrack.Maximum = 10000;
            this.timeTrack.Name = "timeTrack";
            this.timeTrack.Size = new System.Drawing.Size(300, 45);
            this.timeTrack.TabIndex = 4;
            this.timeTrack.TickStyle = System.Windows.Forms.TickStyle.None;
            this.timeTrack.Scroll += new System.EventHandler(this.TimeTrack_Scroll);
            //
            // timeLabel
            //
            this.timeLabel.AutoSize = true;
            this.timeLabel.Name = "timeLabel";
            this.timeLabel.Padding = new System.Windows.Forms.Padding(0, 6, 0, 0);
            this.timeLabel.TabIndex = 5;
            this.timeLabel.Text = "0:00:00.0 / 0:00:00.0";
            //
            // speedBox
            //
            this.speedBox.DropDownStyle = System.Windows.Forms.ComboBoxStyle.DropDownList;
            this.speedBox.Items.AddRange(new object[] {
            "0.25x",
            "0.5x",
            "0.75x",
            "1x",
            "1.25x",
            "1.5x",
            "2x",
            "3x"});
            this.speedBox.Name = "speedBox";
            this.speedBox.Size = new System.Drawing.Size(60, 23);
            this.speedBox.TabIndex = 6;
            this.speedBox.SelectedIndexChanged += new System.EventHandler(this.Speed_SelectedIndexChanged);
            //
            // repeatCheck
            //
            this.repeatCheck.AutoSize = true;
            this.repeatCheck.Name = "repeatCheck";
            this.repeatCheck.TabIndex = 7;
            this.repeatCheck.Text = "Repeat";
            this.repeatCheck.CheckedChanged += new System.EventHandler(this.Repeat_CheckedChanged);
            //
            // muteButton
            //
            this.muteButton.AutoSize = true;
            this.muteButton.FlatStyle = System.Windows.Forms.FlatStyle.Flat;
            this.muteButton.Name = "muteButton";
            this.muteButton.TabIndex = 8;
            this.muteButton.Text = "Mute";
            this.muteButton.Click += new System.EventHandler(this.Mute_Click);
            //
            // volumeTrack
            //
            this.volumeTrack.Maximum = 100;
            this.volumeTrack.Name = "volumeTrack";
            this.volumeTrack.Size = new System.Drawing.Size(100, 45);
            this.volumeTrack.TabIndex = 9;
            this.volumeTrack.TickStyle = System.Windows.Forms.TickStyle.None;
            this.volumeTrack.Scroll += new System.EventHandler(this.VolumeTrack_Scroll);
            //
            // fullscreenButton
            //
            this.fullscreenButton.AutoSize = true;
            this.fullscreenButton.FlatStyle = System.Windows.Forms.FlatStyle.Flat;
            this.fullscreenButton.Name = "fullscreenButton";
            this.fullscreenButton.TabIndex = 10;
            this.fullscreenButton.Text = "Full";
            this.fullscreenButton.Click += new System.EventHandler(this.Fullscreen_Click);
            //
            // OwnPanel
            //
            this.AutoScaleDimensions = new System.Drawing.SizeF(96F, 96F);
            this.AutoScaleMode = System.Windows.Forms.AutoScaleMode.Dpi;
            this.BackColor = System.Drawing.Color.FromArgb(((int)(((byte)(30)))), ((int)(((byte)(32)))), ((int)(((byte)(36)))));
            this.Controls.Add(this.row);
            this.ForeColor = System.Drawing.Color.White;
            this.Name = "OwnPanel";
            this.Size = new System.Drawing.Size(900, 40);
            this.row.ResumeLayout(false);
            this.row.PerformLayout();
            ((System.ComponentModel.ISupportInitialize)(this.timeTrack)).EndInit();
            ((System.ComponentModel.ISupportInitialize)(this.volumeTrack)).EndInit();
            this.ResumeLayout(false);
        }

        #endregion

        private System.Windows.Forms.FlowLayoutPanel row;
        private System.Windows.Forms.Button playButton;
        private System.Windows.Forms.Button stopButton;
        private System.Windows.Forms.Button prevFrameButton;
        private System.Windows.Forms.Button nextFrameButton;
        private System.Windows.Forms.TrackBar timeTrack;
        private System.Windows.Forms.Label timeLabel;
        private System.Windows.Forms.ComboBox speedBox;
        private System.Windows.Forms.CheckBox repeatCheck;
        private System.Windows.Forms.Button muteButton;
        private System.Windows.Forms.TrackBar volumeTrack;
        private System.Windows.Forms.Button fullscreenButton;
    }
}
