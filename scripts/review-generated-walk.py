"""Build contact sheets and GIFs from existing PNG frames, without altering them."""
from pathlib import Path
import argparse
import json

from PIL import Image, ImageDraw, ImageFont

DIRECTIONS = ['front', 'front_right', 'right', 'back_right', 'back', 'back_left', 'left', 'front_left']


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('frames', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    timings = [167, 166, 167, 167, 166, 167, 166, 167]
    manifest_path = args.frames / 'manifest.json'
    if manifest_path.exists():
        manifest = json.loads(manifest_path.read_text(encoding='utf-8'))
        timings = manifest.get('recommended_preview_durations_ms', timings)
    if len(timings) != 8 or any(not isinstance(t, int) or t <= 0 for t in timings):
        parser.error('Expected eight positive frame durations in milliseconds')
    # GIF uses 10ms ticks. Round cumulative boundaries to avoid cycle drift.
    boundaries, elapsed = [0], 0
    for duration in timings:
        elapsed += duration
        boundaries.append(((elapsed + 5) // 10) * 10)
    gif_timings = [b - a for a, b in zip(boundaries, boundaries[1:])]
    if any(t <= 0 for t in gif_timings):
        parser.error('Frame duration is too short for GIF playback')
    (args.output / 'timing.json').write_text(json.dumps({
        'source_durations_ms': timings, 'gif_durations_ms': gif_timings,
        'source_cycle_ms': sum(timings), 'gif_cycle_ms': sum(gif_timings),
    }, indent=2) + '\n', encoding='utf-8')
    font = ImageFont.truetype('C:/Windows/Fonts/arial.ttf', 16)
    summary = []
    for direction in DIRECTIONS:
        paths = [args.frames / direction / f'walk_{direction}_{i:02}.png' for i in range(1, 9)]
        if not all(p.exists() for p in paths):
            paths = [args.frames / f'walk_{direction}_{i:02}.png' for i in range(1, 9)]
            if not all(p.exists() for p in paths):
                continue
        strip = Image.new('RGB', (1024, 816), (227, 231, 235))
        draw = ImageDraw.Draw(strip)
        animated = []
        for index, path in enumerate(paths):
            with Image.open(path) as source:
                rgba = source.convert('RGBA')
                thumb = rgba.resize((256, 384), Image.Resampling.LANCZOS)
                x, y = (index % 4) * 256, (index // 4) * 408
                strip.paste(thumb, (x, y + 24), thumb)
                draw.text((x + 10, y + 3), f'{direction} {index+1:02}', font=font, fill=(35, 40, 48))
                slide = Image.new('RGB', (344, 540), (227, 231, 235))
                pet = rgba.resize((344, 516), Image.Resampling.LANCZOS)
                slide.paste(pet, (0, 24), pet)
                ImageDraw.Draw(slide).text((10, 3), f'{direction} {index+1:02}/08', font=font, fill=(35, 40, 48))
                animated.append(slide)
        strip.save(args.output / f'{direction}-contact.png')
        animated[0].save(args.output / f'{direction}.gif', save_all=True, append_images=animated[1:],
                         duration=gif_timings, loop=0, disposal=2)
        summary.append(direction)
    (args.output / 'directions.json').write_text(json.dumps(summary, indent=2) + '\n', encoding='utf-8')
    if len(summary) == 8:
        overview_frames = []
        small_font = ImageFont.truetype('C:/Windows/Fonts/arial.ttf', 14)
        for index in range(1, 9):
            overview = Image.new('RGB', (768, 624), (227, 231, 235))
            draw = ImageDraw.Draw(overview)
            for position, direction in enumerate(DIRECTIONS):
                path = args.frames / f'walk_{direction}_{index:02}.png'
                if not path.exists():
                    path = args.frames / direction / path.name
                with Image.open(path) as source:
                    thumb = source.convert('RGBA').resize((192, 288), Image.Resampling.LANCZOS)
                x, y = (position % 4) * 192, (position // 4) * 312
                overview.paste(thumb, (x, y + 24), thumb)
                draw.text((x+8, y+4), f'{direction} {index:02}/08', font=small_font, fill=(35,40,48))
            overview_frames.append(overview)
        overview_frames[0].save(args.output / 'eight-directions.gif', save_all=True,
                               append_images=overview_frames[1:], loop=0, disposal=2,
                               duration=gif_timings)
    print(json.dumps({'reviewed_directions_available': summary, 'output': str(args.output)}))


if __name__ == '__main__':
    main()
