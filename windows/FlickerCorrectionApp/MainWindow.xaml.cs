/*
 * FlickerCorrection Windows application.
 * Copyright (C) 2026 muzsielod
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See LICENSE.
 */

using Microsoft.Win32;
using System.Diagnostics;
using System.IO;
using System.Windows;
using System.Windows.Media.Imaging;

namespace FlickerCorrectionApp;

public partial class MainWindow : Window
{
    private string? _inputPath;
    private string? _outputPath;
    private string? _enginePath;

    public MainWindow()
    {
        InitializeComponent();
        _enginePath = FindEngine();
        EngineText.Text = _enginePath is null ? "Engine: not found" : "Engine: ready";
    }

    private static string? FindEngine()
    {
        var directory = new DirectoryInfo(AppContext.BaseDirectory);
        for (var depth = 0; directory is not null && depth < 8; depth++, directory = directory.Parent)
        {
            var candidates = new[]
            {
                Path.Combine(directory.FullName, "engine", "flicker-correct.exe"),
                Path.Combine(directory.FullName, "flicker-correct.exe"),
                Path.Combine(directory.FullName, "build", "Release", "flicker-correct.exe"),
                Path.Combine(directory.FullName, "build", "flicker-correct.exe")
            };

            var match = candidates.FirstOrDefault(File.Exists);
            if (match is not null)
                return match;
        }

        return null;
    }

    private static BitmapImage LoadPreview(string path)
    {
        var image = new BitmapImage();
        image.BeginInit();
        image.CacheOption = BitmapCacheOption.OnLoad;
        image.CreateOptions = BitmapCreateOptions.IgnoreImageCache;
        image.UriSource = new Uri(path, UriKind.Absolute);
        image.EndInit();
        image.Freeze();
        return image;
    }

    private void OpenButton_Click(object sender, RoutedEventArgs e)
    {
        var dialog = new OpenFileDialog
        {
            Title = "Open photograph",
            Filter = "Photographs|*.jpg;*.jpeg;*.png;*.tif;*.tiff;*.bmp;*.webp|All files|*.*",
            CheckFileExists = true,
            Multiselect = false
        };

        if (dialog.ShowDialog(this) != true)
            return;

        try
        {
            _inputPath = dialog.FileName;
            _outputPath = null;
            OriginalImage.Source = LoadPreview(_inputPath);
            CorrectedImage.Source = null;
            OriginalPlaceholder.Visibility = Visibility.Collapsed;
            CorrectedPlaceholder.Visibility = Visibility.Visible;
            ProcessButton.IsEnabled = true;
            OutputFolderButton.IsEnabled = false;
            StatusText.Text = "Loaded: " + Path.GetFileName(_inputPath);
        }
        catch (Exception exception)
        {
            MessageBox.Show(this, exception.Message, "Could not open photograph",
                MessageBoxButton.OK, MessageBoxImage.Error);
        }
    }

    private async void ProcessButton_Click(object sender, RoutedEventArgs e)
    {
        if (_inputPath is null)
            return;

        _enginePath = FindEngine();
        if (_enginePath is null)
        {
            MessageBox.Show(this,
                "The flicker-correction engine was not found. Build the project with scripts/build-windows.ps1, or place flicker-correct.exe and its OpenCV DLL dependencies in an 'engine' folder beside this application.",
                "Engine not found", MessageBoxButton.OK, MessageBoxImage.Warning);
            return;
        }

        _outputPath = CreateOutputPath(_inputPath);
        ProcessButton.IsEnabled = false;
        OpenButton.IsEnabled = false;
        StatusText.Text = "Analysing and correcting horizontal flicker…";

        try
        {
            var startInfo = new ProcessStartInfo
            {
                FileName = _enginePath,
                WorkingDirectory = Path.GetDirectoryName(_enginePath)!,
                UseShellExecute = false,
                RedirectStandardOutput = true,
                RedirectStandardError = true,
                CreateNoWindow = true
            };
            startInfo.ArgumentList.Add(_inputPath);
            startInfo.ArgumentList.Add(_outputPath);
            startInfo.ArgumentList.Add("--strength");
            startInfo.ArgumentList.Add("0.80");

            using var process = new Process { StartInfo = startInfo };
            if (!process.Start())
                throw new InvalidOperationException("Could not start the correction engine.");

            var standardOutputTask = process.StandardOutput.ReadToEndAsync();
            var standardErrorTask = process.StandardError.ReadToEndAsync();
            await process.WaitForExitAsync();

            var standardOutput = await standardOutputTask;
            var standardError = await standardErrorTask;

            if (process.ExitCode != 0 || !File.Exists(_outputPath))
            {
                var details = string.IsNullOrWhiteSpace(standardError)
                    ? standardOutput
                    : standardError;
                throw new InvalidOperationException(
                    string.IsNullOrWhiteSpace(details)
                        ? "Correction engine exited with code " + process.ExitCode + "."
                        : details.Trim());
            }

            CorrectedImage.Source = LoadPreview(_outputPath);
            CorrectedPlaceholder.Visibility = Visibility.Collapsed;
            OutputFolderButton.IsEnabled = true;

            var report = string.IsNullOrWhiteSpace(standardOutput)
                ? "Processing completed."
                : standardOutput.Trim().Replace(Environment.NewLine, "  ");
            StatusText.Text = "Saved: " + Path.GetFileName(_outputPath) + "  •  " + report;
        }
        catch (Exception exception)
        {
            StatusText.Text = "Processing failed.";
            MessageBox.Show(this, exception.Message, "Flicker correction failed",
                MessageBoxButton.OK, MessageBoxImage.Error);
        }
        finally
        {
            OpenButton.IsEnabled = true;
            ProcessButton.IsEnabled = _inputPath is not null;
        }
    }

    private static string CreateOutputPath(string inputPath)
    {
        var directory = Path.GetDirectoryName(inputPath)!;
        var name = Path.GetFileNameWithoutExtension(inputPath);
        var extension = Path.GetExtension(inputPath);
        var candidate = Path.Combine(directory, name + "_flicker-corrected" + extension);
        var suffix = 2;

        while (File.Exists(candidate))
        {
            candidate = Path.Combine(directory,
                name + "_flicker-corrected-" + suffix + extension);
            suffix++;
        }

        return candidate;
    }

    private void OutputFolderButton_Click(object sender, RoutedEventArgs e)
    {
        if (_outputPath is null || !File.Exists(_outputPath))
            return;

        Process.Start(new ProcessStartInfo
        {
            FileName = "explorer.exe",
            Arguments = "/select," + (char)34 + _outputPath + (char)34,
            UseShellExecute = true
        });
    }
}
