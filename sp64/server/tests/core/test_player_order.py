"""Run without a game installation or compiled server."""
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from player_order import answer, brief, find, pending, reply, stop


class PlayerOrders(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.run = Path(folder.name)

    def publish(self, seq):
        path = self.run / f'request-{seq}.json'
        path.write_text(json.dumps({'seq': seq, 'options': [{'kind': 'end'}]}))
        return path

    def test_out_of_date_and_invalid_choices(self):
        self.assertIsNone(pending(self.run))
        self.publish(9)
        self.publish(10)
        self.assertEqual(pending(self.run)['seq'], 10)
        for seq, choice in [(9, 1), (10, 0), (10, 2), (11, 1)]:
            with self.assertRaises(ValueError):
                answer(self.run, seq, choice)
        self.assertEqual(list(self.run.glob('reply-*')), [])

    def test_only_one_reply_per_decision(self):
        self.publish(1)
        answer(self.run, 1, 1)
        self.assertEqual((self.run / 'reply-1.txt').read_bytes(), b'1')
        self.assertIsNone(pending(self.run))
        with self.assertRaises(ValueError):
            answer(self.run, 1, 1)
        self.publish(2)
        self.assertEqual(pending(self.run)['seq'], 2)

    def test_two_controllers_cannot_answer_the_same_decision(self):
        self.publish(1)
        reply(self.run, 1, 1)
        with self.assertRaises(OSError):
            reply(self.run, 1, 2)
        self.assertEqual((self.run / 'reply-1.txt').read_bytes(), b'1')
        self.assertEqual(len(list(self.run.iterdir())), 2)  # no temporary file is left

    def test_stop_answers_the_pending_decision(self):
        with self.assertRaises(ValueError):
            stop(self.run)
        self.publish(3)
        stop(self.run)
        self.assertEqual((self.run / 'reply-3.txt').read_bytes(), b'0')

    def test_brief_menu(self):
        def tile(x, y, **more):
            return dict(x=x, y=y, revealed=True, visible=True, terrain='TERRAIN_GRASS', owner=-1, **more)
        unit = dict(id=7, type='UNIT_WORKER', x=1, y=1, moves=90, combat=0, damage=0, ready=True, plot=tile(1, 1),
                    neighbors=[tile(2, 1, hills=True, resource='RESOURCE_IRON'), tile(0, 1, mountain=True)])
        state = dict(turn=3, player=0, gold=5, science=1, culture=2, nextPolicyCost=20, faith=0, happiness=9, tech='',
                     freePolicies=1, freeTechs=0, moveDenominator=60, units=[unit],
                     cities=[dict(id=1, name='Rome', x=5, y=5, population=2, production='', damage=0, puppet=False)])
        options = [dict(kind='move', id=7, x=2, y=1, fog=2, canImprove=True), dict(kind='skip', id=7),
                   dict(kind='research', id=4, type='TECH_MINING'), dict(kind='train', id=1, item=9, type='UNIT_SCOUT', turns=4)]
        text = brief(dict(seq=8, state=state, options=options)).splitlines()
        self.assertIn('research none  freePolicies 1', text[0])
        self.assertIn('makes nothing', text[1])
        self.assertIn('moves 1.5', text[2])
        self.assertEqual(text[3:], ['  no way to (0,1) GRASS mountain', 'seq 8, choose one:',
                                    '1 move 7 (2,1) GRASS IRON hills reveals 2 can improve it', '2 skip 7',
                                    '3 research TECH_MINING', '4 train 1 UNIT_SCOUT 4 turns'])
        self.assertTrue(brief(dict(seq=9, state=state, options=[dict(kind='end')])).endswith('1 end'))
        menu = dict(seq=8, state=state, options=options + [dict(kind='skip', id=70)])
        self.assertEqual([find(menu, s) for s in ('move 7 (2,1)', 'skip 7', 'research TECH_MINING', 'skip 70')], [1, 2, 3, 5])
        for wrong in ('skip', 'skip 8', 'research TECH_MIN'):
            with self.assertRaises(ValueError):
                find(menu, wrong)
        enemy = dict(type='UNIT_WARRIOR', owner=63, combat=8, damage=20)
        leader = dict(id=3, civilization='CIVILIZATION_ROME', question='wants a common war', about='CIVILIZATION_EGYPT')
        text = brief(dict(seq=9, state=dict(state, leader=leader), options=[
            dict(kind='answer', id=3, item=1, type='refuse'), dict(kind='shoot', id=7, x=3, y=3, enemies=[enemy])]))
        self.assertTrue(text.endswith('leader 3 CIVILIZATION_ROME wants a common war: CIVILIZATION_EGYPT\nseq 9, choose one:\n'
                                      '1 answer 3 refuse\n2 shoot 7 (3,3) UNIT_WARRIOR of 63 strength 8 damage 20'))


if __name__ == '__main__':
    unittest.main()
